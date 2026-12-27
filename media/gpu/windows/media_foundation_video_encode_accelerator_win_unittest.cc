// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/media_foundation_video_encode_accelerator_win.h"

#include <objbase.h>

#include <codecapi.h>
#include <d3d11.h>
#include <dxgi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/win/scoped_handle.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "media/base/bitrate.h"
#include "media/base/bitstream_buffer.h"
#include "media/base/encoder_status.h"
#include "media/base/media_log.h"
#include "media/base/media_util.h"
#include "media/base/video_codecs.h"
#include "media/base/video_frame.h"
#include "media/base/win/d3d11_mocks.h"
#include "media/base/win/dxgi_device_manager.h"
#include "media/base/win/mf_initializer.h"
#include "media/gpu/windows/mf_video_encoder_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"

using ::testing::_;
using ::testing::Property;
using ::testing::Return;

namespace media {

namespace {

class MockEncoderClient : public VideoEncodeAccelerator::Client {
 public:
  void RequireBitstreamBuffers(unsigned int input_count,
                               const gfx::Size& input_coded_size,
                               size_t output_buffer_size) override {}
  void BitstreamBufferReady(int32_t bitstream_buffer_id,
                            const BitstreamBufferMetadata& metadata) override {}
  void NotifyErrorStatus(const EncoderStatus& status) override {
    status_ = status;
  }
  void NotifyEncoderInfoChange(const VideoEncoderInfo& info) override {}

  EncoderStatus GetLastStatus() const { return status_; }

 private:
  EncoderStatus status_ = EncoderStatus::Codes::kOk;
};

class MockD3D11Texture2D
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          ID3D11Texture2D> {
 public:
  MockD3D11Texture2D() = default;
  explicit MockD3D11Texture2D(Microsoft::WRL::ComPtr<ID3D11Device> device)
      : device_(std::move(device)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid,
                                           void** ppvObject) override {
    if (riid == __uuidof(IDXGIKeyedMutex) && keyed_mutex_) {
      return keyed_mutex_.CopyTo(
          reinterpret_cast<IDXGIKeyedMutex**>(ppvObject));
    }
    return RuntimeClass::QueryInterface(riid, ppvObject);
  }

  void SetKeyedMutex(Microsoft::WRL::ComPtr<IDXGIKeyedMutex> keyed_mutex) {
    keyed_mutex_ = std::move(keyed_mutex);
  }

  MOCK_METHOD(void,
              GetDesc,
              (D3D11_TEXTURE2D_DESC * pDesc),
              (override, Calltype(STDMETHODCALLTYPE)));

  // Dummy implementations for ID3D11Texture2D pure virtuals.
  void STDMETHODCALLTYPE GetDevice(ID3D11Device** ppDevice) override {
    if (device_) {
      device_.CopyTo(ppDevice);
    }
  }
  HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID guid,
                                           UINT* pDataSize,
                                           void* pData) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID guid,
                                           UINT DataSize,
                                           const void* pData) override {
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE
  SetPrivateDataInterface(REFGUID guid, const IUnknown* pData) override {
    return E_NOTIMPL;
  }
  void STDMETHODCALLTYPE
  GetType(D3D11_RESOURCE_DIMENSION* pResourceDimension) override {}
  void STDMETHODCALLTYPE SetEvictionPriority(UINT EvictionPriority) override {}
  UINT STDMETHODCALLTYPE GetEvictionPriority() override { return 0; }

 private:
  Microsoft::WRL::ComPtr<IDXGIKeyedMutex> keyed_mutex_;
  Microsoft::WRL::ComPtr<ID3D11Device> device_;
};

class MockVideoEncodeAcceleratorClient : public VideoEncodeAccelerator::Client {
 public:
  MOCK_METHOD(void,
              RequireBitstreamBuffers,
              (unsigned int, const gfx::Size&, size_t),
              (override));
  MOCK_METHOD(void,
              BitstreamBufferReady,
              (int32_t, const BitstreamBufferMetadata&),
              (override));
  MOCK_METHOD(void, NotifyErrorStatus, (const EncoderStatus&), (override));
  MOCK_METHOD(void,
              NotifyEncoderInfoChange,
              (const VideoEncoderInfo&),
              (override));
};

class TestDXGIDeviceManager : public DXGIDeviceManager {
 public:
  explicit TestDXGIDeviceManager(
      Microsoft::WRL::ComPtr<ID3D11Device> d3d_device)
      : DXGIDeviceManager(nullptr, 0, CHROME_LUID{0, 0}),
        d3d_device_(std::move(d3d_device)) {}

  Microsoft::WRL::ComPtr<ID3D11Device> GetDevice() override {
    return d3d_device_;
  }

 protected:
  ~TestDXGIDeviceManager() override = default;

 private:
  Microsoft::WRL::ComPtr<ID3D11Device> d3d_device_;
};

class TestMediaFoundationVideoEncodeAccelerator
    : public MediaFoundationVideoEncodeAccelerator {
 public:
  using MediaFoundationVideoEncodeAccelerator::
      ConfigureEncoderModesAndParametersForTesting;
  using MediaFoundationVideoEncodeAccelerator::InitializeForTesting;
  using MediaFoundationVideoEncodeAccelerator::set_gop_length_for_testing;
  using MediaFoundationVideoEncodeAccelerator::
      SetDxgiResourceMappingRequiredForTesting;
  using MediaFoundationVideoEncodeAccelerator::SetEncoderForTesting;
  using MediaFoundationVideoEncodeAccelerator::TriggerMediaEventForTesting;

  TestMediaFoundationVideoEncodeAccelerator(
      const gpu::GpuPreferences& gpu_preferences,
      const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
      CHROME_LUID luid)
      : MediaFoundationVideoEncodeAccelerator(gpu_preferences,
                                              gpu_workarounds,
                                              luid) {}
  ~TestMediaFoundationVideoEncodeAccelerator() override = default;

  void SetupForTesting(Client* client,
                       scoped_refptr<DXGIDeviceManager> dxgi_device_manager) {
    InitializeForTesting(client, std::make_unique<NullMediaLog>(),
                         gfx::Size(1280, 720), std::move(dxgi_device_manager));
  }
};

class FakeMFMediaEventGenerator
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMFMediaEventGenerator> {
 public:
  STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event_out) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback,
                             IUnknown* state) override {
    return S_OK;
  }
  STDMETHODIMP EndGetEvent(IMFAsyncResult* result,
                           IMFMediaEvent** event_out) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP QueueEvent(MediaEventType type,
                          REFGUID extended_type,
                          HRESULT status,
                          const PROPVARIANT* value) override {
    return E_NOTIMPL;
  }
};

class FakeMFTransform
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMFTransform,
          ICodecAPI> {
 public:
  STDMETHODIMP GetStreamLimits(DWORD* input_minimum,
                               DWORD* input_maximum,
                               DWORD* output_minimum,
                               DWORD* output_maximum) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetStreamCount(DWORD* input_streams,
                              DWORD* output_streams) override {
    *input_streams = 1;
    *output_streams = 1;
    return S_OK;
  }
  STDMETHODIMP GetStreamIDs(DWORD input_ids_size,
                            DWORD* input_ids,
                            DWORD output_ids_size,
                            DWORD* output_ids) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetInputStreamInfo(DWORD input_stream_id,
                                  MFT_INPUT_STREAM_INFO* stream_info) override {
    *stream_info = {};
    return S_OK;
  }
  STDMETHODIMP GetOutputStreamInfo(
      DWORD output_stream_id,
      MFT_OUTPUT_STREAM_INFO* stream_info) override {
    return E_NOTIMPL;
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
    return E_NOTIMPL;
  }
  STDMETHODIMP SetInputType(DWORD input_stream_index,
                            IMFMediaType* type,
                            DWORD flags) override {
    if (!type) {
      current_input_type.Reset();
      events.push_back("set_input_null");
      return S_OK;
    }
    if (reject_full_range_input &&
        MFGetAttributeUINT32(type, MF_MT_VIDEO_NOMINAL_RANGE,
                             MFNominalRange_Unknown) == MFNominalRange_0_255) {
      events.push_back("set_input_rejected");
      return MF_E_INVALIDTYPE;
    }
    current_input_type = type;
    events.push_back("set_input");
    return S_OK;
  }
  STDMETHODIMP SetOutputType(DWORD output_stream_index,
                             IMFMediaType* type,
                             DWORD flags) override {
    if (!type) {
      current_output_type.Reset();
      events.push_back("set_output_null");
      return S_OK;
    }
    current_output_type = type;
    events.push_back("set_output");
    return S_OK;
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
    switch (message) {
      case MFT_MESSAGE_COMMAND_FLUSH:
        events.push_back("flush");
        break;
      case MFT_MESSAGE_COMMAND_DRAIN:
        events.push_back("drain");
        break;
      case MFT_MESSAGE_NOTIFY_END_OF_STREAM:
        events.push_back("end_of_stream");
        break;
      case MFT_MESSAGE_NOTIFY_END_STREAMING:
        events.push_back("end_streaming");
        break;
      case MFT_MESSAGE_NOTIFY_BEGIN_STREAMING:
        events.push_back("begin_streaming");
        break;
      case MFT_MESSAGE_NOTIFY_START_OF_STREAM:
        events.push_back("start_of_stream");
        break;
      default:
        break;
    }
    return S_OK;
  }
  STDMETHODIMP ProcessInput(DWORD input_stream_index,
                            IMFSample* sample,
                            DWORD flags) override {
    if (reject_next_process_input_count > 0) {
      --reject_next_process_input_count;
      events.push_back("process_input_not_accepting");
      return MF_E_NOTACCEPTING;
    }
    LONGLONG sample_time = 0;
    HRESULT hr = sample->GetSampleTime(&sample_time);
    if (FAILED(hr)) {
      return hr;
    }
    queued_sample_times.push_back(sample_time);
    events.push_back("process_input:" + base::NumberToString(sample_time / 10));
    return S_OK;
  }
  STDMETHODIMP ProcessOutput(DWORD flags,
                             DWORD output_samples_count,
                             MFT_OUTPUT_DATA_BUFFER* output_samples,
                             DWORD* status) override {
    if (queued_sample_times.empty()) {
      return MF_E_TRANSFORM_NEED_MORE_INPUT;
    }
    const LONGLONG sample_time = queued_sample_times.front();
    queued_sample_times.pop_front();

    ComMFSample sample;
    HRESULT hr = MFCreateSample(&sample);
    if (FAILED(hr)) {
      return hr;
    }
    ComMFMediaBuffer buffer;
    hr = MFCreateMemoryBuffer(4, &buffer);
    if (FAILED(hr)) {
      return hr;
    }
    hr = buffer->SetCurrentLength(4);
    if (FAILED(hr)) {
      return hr;
    }
    hr = sample->AddBuffer(buffer.Get());
    if (FAILED(hr)) {
      return hr;
    }
    hr = sample->SetSampleTime(sample_time);
    if (FAILED(hr)) {
      return hr;
    }
    if (!output_clean_points.empty()) {
      const bool clean_point = output_clean_points.front();
      output_clean_points.pop_front();
      if (clean_point) {
        hr = sample->SetUINT32(MFSampleExtension_CleanPoint, 1);
        if (FAILED(hr)) {
          return hr;
        }
      }
    }
    output_samples->pSample = sample.Detach();
    *status = 0;
    return S_OK;
  }

  // ICodecAPI implementation.
  STDMETHODIMP IsSupported(const GUID* api) override { return E_NOTIMPL; }
  STDMETHODIMP IsModifiable(const GUID* api) override { return E_NOTIMPL; }
  STDMETHODIMP GetParameterRange(const GUID* api,
                                 VARIANT* value_min,
                                 VARIANT* value_max,
                                 VARIANT* stepping_delta) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetParameterValues(const GUID* api,
                                  VARIANT** values,
                                  ULONG* values_count) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetDefaultValue(const GUID* api, VARIANT* value) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetValue(const GUID* api, VARIANT* value) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP SetValue(const GUID* api, VARIANT* value) override {
    if (api && value && value->vt == VT_UI4) {
      if (IsEqualGUID(*api, CODECAPI_AVEncVideoForceKeyFrame) &&
          value->ulVal == 1) {
        events.push_back("force_keyframe");
      } else if (IsEqualGUID(*api, CODECAPI_AVEncCommonRateControlMode)) {
        rate_control_mode = value->ulVal;
      } else if (IsEqualGUID(*api, CODECAPI_AVEncCommonMeanBitRate)) {
        mean_bitrate = value->ulVal;
      } else if (IsEqualGUID(*api, CODECAPI_AVEncCommonMaxBitRate)) {
        max_bitrate = value->ulVal;
      } else if (IsEqualGUID(*api, CODECAPI_AVEncMPVGOPSize)) {
        gop_size_attempts.push_back(value->ulVal);
        auto it = gop_size_set_results.find(value->ulVal);
        if (it != gop_size_set_results.end()) {
          return it->second;
        }
      }
    }
    return S_OK;
  }
  STDMETHODIMP RegisterForEvent(const GUID* api, LONG_PTR user_data) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP UnregisterForEvent(const GUID* api) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP SetAllDefaults() override { return E_NOTIMPL; }
  STDMETHODIMP SetValueWithNotify(const GUID* api,
                                  VARIANT* value,
                                  GUID** changed_param,
                                  ULONG* changed_param_count) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP SetAllDefaultsWithNotify(GUID** changed_param,
                                        ULONG* changed_param_count) override {
    return E_NOTIMPL;
  }
  STDMETHODIMP GetAllSettings(IStream* stream) override { return E_NOTIMPL; }
  STDMETHODIMP SetAllSettings(IStream* stream) override { return E_NOTIMPL; }
  STDMETHODIMP SetAllSettingsWithNotify(IStream* stream,
                                        GUID** changed_param,
                                        ULONG* changed_param_count) override {
    return E_NOTIMPL;
  }

  bool reject_full_range_input = false;
  int reject_next_process_input_count = 0;
  base::flat_map<uint32_t, HRESULT> gop_size_set_results;
  std::vector<uint32_t> gop_size_attempts;
  ComMFMediaType current_input_type;
  ComMFMediaType current_output_type;
  std::optional<uint32_t> rate_control_mode;
  std::optional<uint32_t> mean_bitrate;
  std::optional<uint32_t> max_bitrate;
  base::circular_deque<LONGLONG> queued_sample_times;
  base::circular_deque<bool> output_clean_points;
  std::vector<std::string> events;
};

void ExpectMediaTypeColorValues(IMFMediaType* type,
                                MFVideoPrimaries primaries,
                                MFVideoTransferFunction transfer,
                                MFVideoTransferMatrix matrix,
                                MFNominalRange range) {
  ASSERT_NE(type, nullptr);
  EXPECT_EQ(MFGetAttributeUINT32(type, MF_MT_VIDEO_PRIMARIES,
                                 MFVideoPrimaries_Unknown),
            static_cast<UINT32>(primaries));
  EXPECT_EQ(MFGetAttributeUINT32(type, MF_MT_TRANSFER_FUNCTION,
                                 MFVideoTransFunc_Unknown),
            static_cast<UINT32>(transfer));
  EXPECT_EQ(MFGetAttributeUINT32(type, MF_MT_YUV_MATRIX,
                                 MFVideoTransferMatrix_Unknown),
            static_cast<UINT32>(matrix));
  EXPECT_EQ(MFGetAttributeUINT32(type, MF_MT_VIDEO_NOMINAL_RANGE,
                                 MFNominalRange_Unknown),
            static_cast<UINT32>(range));
}

}  // namespace

class MediaFoundationVideoEncodeAcceleratorTest : public ::testing::Test {
 protected:
  void SetUpFakeEncoder(TestMediaFoundationVideoEncodeAccelerator* encoder,
                        VideoEncodeAccelerator::Client* client,
                        Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device) {
    encoder->InitializeForTesting(
        client, std::make_unique<NullMediaLog>(), gfx::Size(1920, 1080),
        DXGIDeviceManager::Create(CHROME_LUID{0, 0}, d3d11_device.Get()));
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
};

class MediaFoundationVideoEncodeAcceleratorAlignmentTest
    : public MediaFoundationVideoEncodeAcceleratorTest,
      public ::testing::WithParamInterface<VideoPixelFormat> {};

TEST_P(MediaFoundationVideoEncodeAcceleratorAlignmentTest,
       RejectUnalignedVisibleRect) {
  // Step 1: Initialize a D3D11 device. Try hardware first, then fallback to
  // WARP (software) if unavailable.
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
  HRESULT hr =
      D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr,
                        0, D3D11_SDK_VERSION, &d3d11_device, nullptr, &context);
  if (FAILED(hr)) {
    hr =
        D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
                          D3D11_SDK_VERSION, &d3d11_device, nullptr, &context);
    if (FAILED(hr)) {
      GTEST_SKIP() << "D3D11 device creation failed";
    }
  }

  // Step 2: Set up a fake MediaFoundationVideoEncodeAccelerator with a mock
  // client.
  auto encoder = base::WrapUnique(new TestMediaFoundationVideoEncodeAccelerator(
      gpu::GpuPreferences(), gpu::GpuDriverBugWorkarounds(),
      CHROME_LUID{0, 0}));

  MockEncoderClient client;
  SetUpFakeEncoder(encoder.get(), &client, d3d11_device);

  // Step 3: Define an intentionally unaligned visible_rect (odd
  // coordinates/dimensions) for a 4:2:0 format.
  gfx::Rect visible_rect(1, 1, 1919, 1079);
  gfx::Size natural_size(1919, 1079);
  VideoPixelFormat format = GetParam();
  scoped_refptr<VideoFrame> frame;

  if (format == PIXEL_FORMAT_NV12) {
    // Step 4a: For NV12, simulate a GPU-backed frame. Create a shared D3D11
    // texture and wrap it in a SharedImage and VideoFrame.
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = 1920;
    desc.Height = 1080;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_NV12;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE |
                     D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    hr = d3d11_device->CreateTexture2D(&desc, nullptr, &texture);
    ASSERT_HRESULT_SUCCEEDED(hr);

    Microsoft::WRL::ComPtr<IDXGIResource1> dxgi_resource;
    hr = texture.As(&dxgi_resource);
    ASSERT_HRESULT_SUCCEEDED(hr);

    HANDLE shared_handle;
    hr = dxgi_resource->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ,
                                           nullptr, &shared_handle);
    ASSERT_HRESULT_SUCCEEDED(hr);

    gfx::GpuMemoryBufferHandle gmb_handle{
        gfx::DXGIHandle(base::win::ScopedHandle(shared_handle))};
    gmb_handle.type = gfx::GpuMemoryBufferType::DXGI_SHARED_HANDLE;

    auto test_sii = base::MakeRefCounted<gpu::TestSharedImageInterface>();
    auto shared_image = test_sii->CreateSharedImage(
        {viz::MultiPlaneFormat::kNV12, gfx::Size(1920, 1080), gfx::ColorSpace(),
         gpu::SHARED_IMAGE_USAGE_DISPLAY_READ,
         "MediaFoundationVideoEncodeAcceleratorTest"},
        gpu::kNullSurfaceHandle, gfx::BufferUsage::GPU_READ,
        std::move(gmb_handle));

    frame = VideoFrame::WrapMappableSharedImage(
        std::move(shared_image), test_sii->GenVerifiedSyncToken(),
        base::DoNothing(), visible_rect, natural_size, base::TimeDelta());
  } else {
    // Step 4b: For memory-backed frames (I420, YV12, NV21), use
    // CreateZeroInitializedFrame instead of D3D texture mocks.
    frame = VideoFrame::CreateZeroInitializedFrame(
        format, gfx::Size(1920, 1080), visible_rect, natural_size,
        base::TimeDelta());
  }

  if (!frame) {
    // Step 5: Check if the frame was successfully created.
    // VideoFrame::CreateZeroInitializedFrame natively validates alignment and
    // might return null, in which case we safely skip.
    GTEST_SKIP() << "Cannot create unaligned frame natively for format "
                 << format;
  }

  encoder->Encode(frame, false);
  task_environment_.RunUntilIdle();

  // Step 6: Attempt to encode the frame. Because the visible_rect is unaligned,
  // the encoder should immediately reject the frame and safely report
  // kInvalidInputFrame via the client.
  EXPECT_EQ(client.GetLastStatus().code(),
            EncoderStatus::Codes::kInvalidInputFrame);
}

class MediaFoundationVideoEncodeAcceleratorKeyedMutexTimeoutTest
    : public ::testing::Test {
 public:
  MediaFoundationVideoEncodeAcceleratorKeyedMutexTimeoutTest() = default;

  void SetUp() override {
    mock_d3d11_device_ = Microsoft::WRL::Make<D3D11DeviceMock>();
    mock_d3d11_device_context_ = Microsoft::WRL::Make<D3D11DeviceContextMock>();
    mock_d3d11_video_device_ = Microsoft::WRL::Make<D3D11VideoDeviceMock>();
    mock_d3d11_video_context_ = Microsoft::WRL::Make<D3D11VideoContextMock>();

    ON_CALL(*mock_d3d11_device_.Get(), QueryInterface)
        .WillByDefault([this](REFIID riid, void** ppv) {
          if (riid == __uuidof(ID3D11Device1)) {
            mock_d3d11_device_->AddRef();
            *ppv = static_cast<ID3D11Device*>(mock_d3d11_device_.Get());
            return S_OK;
          } else if (riid == __uuidof(ID3D11VideoDevice1)) {
            mock_d3d11_video_device_->AddRef();
            *ppv = static_cast<ID3D11VideoDevice1*>(
                mock_d3d11_video_device_.Get());
            return S_OK;
          }
          return mock_d3d11_device_->RuntimeClass::QueryInterface(riid, ppv);
        });
    ON_CALL(*mock_d3d11_device_.Get(), CreateTexture2D)
        .WillByDefault([](const D3D11_TEXTURE2D_DESC*,
                          const D3D11_SUBRESOURCE_DATA*,
                          ID3D11Texture2D** ppTexture2D) {
          if (ppTexture2D) {
            auto texture = Microsoft::WRL::Make<D3D11Texture2DMock>();
            ON_CALL(*texture.Get(), QueryInterface)
                .WillByDefault([texture_ptr = texture.Get()](REFIID riid,
                                                             void** ppv) {
                  return texture_ptr->RuntimeClass::QueryInterface(riid, ppv);
                });
            *ppTexture2D = texture.Detach();
          }
          return S_OK;
        });
    ON_CALL(*mock_d3d11_device_.Get(), GetImmediateContext)
        .WillByDefault([this](ID3D11DeviceContext** ppImmediateContext) {
          if (ppImmediateContext) {
            mock_d3d11_device_context_.CopyTo(ppImmediateContext);
          }
        });
    ON_CALL(*mock_d3d11_device_context_.Get(), QueryInterface)
        .WillByDefault([this](REFIID riid, void** ppv) {
          if (riid == __uuidof(ID3D11VideoContext1)) {
            mock_d3d11_video_context_->AddRef();
            *ppv = static_cast<ID3D11VideoContext1*>(
                mock_d3d11_video_context_.Get());
            return S_OK;
          }
          return mock_d3d11_device_context_->RuntimeClass::QueryInterface(riid,
                                                                          ppv);
        });
    gpu::GpuPreferences gpu_preferences;
    gpu::GpuDriverBugWorkarounds gpu_workarounds;
    encoder_ = std::make_unique<TestMediaFoundationVideoEncodeAccelerator>(
        gpu_preferences, gpu_workarounds, CHROME_LUID{0, 0});

    encoder_->SetupForTesting(
        &client_,
        base::MakeRefCounted<TestDXGIDeviceManager>(mock_d3d11_device_));
  }

  void TearDown() override {
    if (encoder_) {
      encoder_.release()->Destroy();
    }
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  MockVideoEncodeAcceleratorClient client_;
  Microsoft::WRL::ComPtr<D3D11DeviceMock> mock_d3d11_device_;
  Microsoft::WRL::ComPtr<D3D11DeviceContextMock> mock_d3d11_device_context_;
  Microsoft::WRL::ComPtr<D3D11VideoDeviceMock> mock_d3d11_video_device_;
  Microsoft::WRL::ComPtr<D3D11VideoContextMock> mock_d3d11_video_context_;
  std::unique_ptr<TestMediaFoundationVideoEncodeAccelerator> encoder_;
};

// Tests that if the keyed mutex cannot be acquired (e.g. returns WAIT_TIMEOUT),
// the encoder drops the frame and signals an error instead of silently
// proceeding and encoding uninitialized GPU VRAM.
TEST_F(MediaFoundationVideoEncodeAcceleratorKeyedMutexTimeoutTest,
       RejectFrameOnKeyedMutexTimeout) {
  // 1. Set up a mock keyed mutex that simulates a WAIT_TIMEOUT scenario.
  auto mock_keyed_mutex = Microsoft::WRL::Make<DXGIKeyedMutexMock>();
  EXPECT_CALL(*mock_keyed_mutex.Get(), AcquireSync(0, _))
      .WillOnce(Return(WAIT_TIMEOUT));

  // 2. Set up a mock texture that returns the mock keyed mutex when queried.
  auto mock_texture =
      Microsoft::WRL::Make<MockD3D11Texture2D>(mock_d3d11_device_);
  mock_texture->SetKeyedMutex(mock_keyed_mutex);

  // Give the texture a valid description so the encoder doesn't fail early.
  D3D11_TEXTURE2D_DESC desc = {};
  gfx::Size input_visible_size(1280, 720);
  desc.Width = input_visible_size.width();
  desc.Height = input_visible_size.height();
  desc.Format = DXGI_FORMAT_NV12;
  EXPECT_CALL(*mock_texture.Get(), GetDesc(_))
      .WillRepeatedly([desc](D3D11_TEXTURE2D_DESC* pDesc) { *pDesc = desc; });

  // 3. Setup the mock D3D11 device to return our mock texture when opening the
  // shared resource.
  EXPECT_CALL(*mock_d3d11_device_.Get(), OpenSharedResource1(_, _, _))
      .WillOnce([&mock_texture](HANDLE, REFIID riid, void** ppv) {
        return mock_texture.CopyTo(riid, ppv);
      });

  // 4. Create a dummy Native Texture backed VideoFrame.
  auto test_sii = base::MakeRefCounted<gpu::TestSharedImageInterface>();
  gfx::GpuMemoryBufferHandle gmb_handle{gfx::DXGIHandle::CreateFakeForTest()};
  const auto si_usage = gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY |
                        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;

  auto shared_image = test_sii->CreateSharedImage(
      {viz::MultiPlaneFormat::kNV12, input_visible_size, gfx::ColorSpace(),
       gpu::SharedImageUsageSet(si_usage),
       "MediaFoundationVideoEncodeAcceleratorTest"},
      gpu::kNullSurfaceHandle, gfx::BufferUsage::GPU_READ,
      std::move(gmb_handle));

  scoped_refptr<VideoFrame> frame = VideoFrame::WrapMappableSharedImage(
      std::move(shared_image), test_sii->GenVerifiedSyncToken(),
      base::NullCallback(), gfx::Rect(input_visible_size), input_visible_size,
      base::TimeDelta());

  VideoEncoder::EncodeOptions options(false);

  // 5. We expect that encoding the frame drops the frame because the texture
  // couldn't be safely acquired, calling BitstreamBufferReady with
  // dropped_frame == true.
  EXPECT_CALL(client_, NotifyErrorStatus(_)).Times(0);
  EXPECT_CALL(client_,
              BitstreamBufferReady(
                  1, Property(&BitstreamBufferMetadata::dropped_frame, true)));

  EXPECT_CALL(*mock_d3d11_device_context_.Get(), CopySubresourceRegion)
      .Times(0);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoProcessorInputView)
      .Times(0);
  EXPECT_CALL(*mock_d3d11_video_device_.Get(), CreateVideoProcessorOutputView)
      .Times(0);
  EXPECT_CALL(*mock_d3d11_video_context_.Get(), VideoProcessorBlt).Times(0);

  // Provide a bitstream buffer for the encoder to return the dropped frame.
  auto shmem = base::UnsafeSharedMemoryRegion::Create(100);
  encoder_->UseOutputBitstreamBuffer(BitstreamBuffer(1, std::move(shmem), 100));

  // 6. Act: Attempt to encode.
  encoder_->Encode(frame, options);
  task_environment_.RunUntilIdle();
}

// Tests that when dxgi_resource_mapping_required_ is true, a frame whose
// format is not NV12 is rejected rather than disclosing uninitialized memory.
TEST_F(MediaFoundationVideoEncodeAcceleratorKeyedMutexTimeoutTest,
       RejectFrameOnDxgiResourceMappingFrameFormatMismatch) {
  encoder_->SetDxgiResourceMappingRequiredForTesting(true);

  gfx::Size input_visible_size(1280, 720);
  auto test_sii = base::MakeRefCounted<gpu::TestSharedImageInterface>();
  gfx::GpuMemoryBufferHandle gmb_handle{gfx::DXGIHandle::CreateFakeForTest()};
  const auto si_usage = gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY |
                        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;

  auto shared_image = test_sii->CreateSharedImage(
      {viz::SinglePlaneFormat::kBGRA_8888, input_visible_size,
       gfx::ColorSpace(), gpu::SharedImageUsageSet(si_usage),
       "MediaFoundationVideoEncodeAcceleratorTest"},
      gpu::kNullSurfaceHandle, gfx::BufferUsage::GPU_READ,
      std::move(gmb_handle));

  scoped_refptr<VideoFrame> frame = VideoFrame::WrapMappableSharedImage(
      std::move(shared_image), test_sii->GenVerifiedSyncToken(),
      base::NullCallback(), gfx::Rect(input_visible_size), input_visible_size,
      base::TimeDelta());
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->format(), PIXEL_FORMAT_ARGB);

  VideoEncoder::EncodeOptions options(false);
  EXPECT_CALL(client_, NotifyErrorStatus(Property(
                           &EncoderStatus::code,
                           EncoderStatus::Codes::kEncoderFailedEncode)));

  encoder_->Encode(frame, options);
}

// Tests that when dxgi_resource_mapping_required_ is true, a frame backed by a
// texture whose DXGI format is not NV12 is rejected rather than disclosing
// uninitialized memory.
TEST_F(MediaFoundationVideoEncodeAcceleratorKeyedMutexTimeoutTest,
       RejectFrameOnDxgiResourceMappingTextureFormatMismatch) {
  encoder_->SetDxgiResourceMappingRequiredForTesting(true);

  auto mock_texture =
      Microsoft::WRL::Make<MockD3D11Texture2D>(mock_d3d11_device_);

  D3D11_TEXTURE2D_DESC desc = {};
  gfx::Size input_visible_size(1280, 720);
  desc.Width = input_visible_size.width();
  desc.Height = input_visible_size.height();
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  EXPECT_CALL(*mock_texture.Get(), GetDesc(_))
      .WillRepeatedly([desc](D3D11_TEXTURE2D_DESC* pDesc) { *pDesc = desc; });

  EXPECT_CALL(*mock_d3d11_device_.Get(), OpenSharedResource1(_, _, _))
      .WillOnce([&mock_texture](HANDLE, REFIID riid, void** ppv) {
        return mock_texture.CopyTo(riid, ppv);
      });

  auto test_sii = base::MakeRefCounted<gpu::TestSharedImageInterface>();
  gfx::GpuMemoryBufferHandle gmb_handle{gfx::DXGIHandle::CreateFakeForTest()};
  const auto si_usage = gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY |
                        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;

  auto shared_image = test_sii->CreateSharedImage(
      {viz::MultiPlaneFormat::kNV12, input_visible_size, gfx::ColorSpace(),
       gpu::SharedImageUsageSet(si_usage),
       "MediaFoundationVideoEncodeAcceleratorTest"},
      gpu::kNullSurfaceHandle, gfx::BufferUsage::GPU_READ,
      std::move(gmb_handle));

  scoped_refptr<VideoFrame> frame = VideoFrame::WrapMappableSharedImage(
      std::move(shared_image), test_sii->GenVerifiedSyncToken(),
      base::NullCallback(), gfx::Rect(input_visible_size), input_visible_size,
      base::TimeDelta());
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->format(), PIXEL_FORMAT_NV12);

  VideoEncoder::EncodeOptions options(false);
  EXPECT_CALL(client_, NotifyErrorStatus(Property(
                           &EncoderStatus::code,
                           EncoderStatus::Codes::kEncoderFailedEncode)));

  encoder_->Encode(frame, options);
}

INSTANTIATE_TEST_SUITE_P(All,
                         MediaFoundationVideoEncodeAcceleratorAlignmentTest,
                         ::testing::Values(PIXEL_FORMAT_NV12,
                                           PIXEL_FORMAT_I420,
                                           PIXEL_FORMAT_YV12,
                                           PIXEL_FORMAT_NV21));

class MediaFoundationVideoEncodeAcceleratorFakeMftTest
    : public ::testing::Test {
 protected:
  static constexpr gfx::Size kFrameSize{64, 64};

  void SetUpEncoder(DriverVendor vendor = DriverVendor::kAMD,
                    int num_temporal_layers = 1,
                    VideoCodecProfile profile = H264PROFILE_BASELINE,
                    int num_bitstream_buffers = 4,
                    gpu::GpuDriverBugWorkarounds workarounds =
                        gpu::GpuDriverBugWorkarounds()) {
    ASSERT_TRUE(InitializeMediaFoundation());

    fake_encoder_ = Microsoft::WRL::Make<FakeMFTransform>();
    fake_event_generator_ = Microsoft::WRL::Make<FakeMFMediaEventGenerator>();

    ComMFMediaType input_type;
    ASSERT_HRESULT_SUCCEEDED(MFCreateMediaType(&input_type));
    ASSERT_HRESULT_SUCCEEDED(
        input_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    ASSERT_HRESULT_SUCCEEDED(
        input_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));

    ComMFMediaType output_type;
    ASSERT_HRESULT_SUCCEEDED(MFCreateMediaType(&output_type));
    ASSERT_HRESULT_SUCCEEDED(
        output_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    const GUID output_subtype =
        VideoCodecProfileToVideoCodec(profile) == VideoCodec::kVP9
            ? MFVideoFormat_VP90
            : MFVideoFormat_H264;
    ASSERT_HRESULT_SUCCEEDED(
        output_type->SetGUID(MF_MT_SUBTYPE, output_subtype));

    encoder_ = std::make_unique<TestMediaFoundationVideoEncodeAccelerator>(
        gpu::GpuPreferences(), workarounds, CHROME_LUID{0, 0});
    encoder_->InitializeForTesting(&client_, std::make_unique<NullMediaLog>(),
                                   kFrameSize, /*dxgi_device_manager=*/nullptr);
    encoder_->SetEncoderForTesting(
        fake_encoder_, fake_event_generator_, std::move(input_type),
        std::move(output_type), vendor, num_temporal_layers, profile);

    required_bitstream_buffer_size_ = 64;
    EXPECT_CALL(client_, NotifyErrorStatus).Times(0);
    ON_CALL(client_, RequireBitstreamBuffers)
        .WillByDefault(
            [this](unsigned int, const gfx::Size&, size_t output_buffer_size) {
              required_bitstream_buffer_size_ = output_buffer_size;
            });
    ON_CALL(client_, BitstreamBufferReady)
        .WillByDefault([this](int32_t, const BitstreamBufferMetadata& md) {
          outputs_.push_back(md);
        });

    ProvideBitstreamBuffers(num_bitstream_buffers);
  }

  void ProvideBitstreamBuffers(int count) {
    for (int i = 0; i < count; ++i) {
      auto shmem = base::UnsafeSharedMemoryRegion::Create(
          required_bitstream_buffer_size_);
      encoder_->UseOutputBitstreamBuffer(
          BitstreamBuffer(next_bitstream_buffer_id_++, std::move(shmem),
                          required_bitstream_buffer_size_));
    }
  }

  void DestroyEncoder() {
    if (encoder_) {
      encoder_.release()->Destroy();
    }
  }

  void TearDown() override { DestroyEncoder(); }

  scoped_refptr<VideoFrame> CreateFrame(base::TimeDelta timestamp,
                                        const gfx::ColorSpace& color_space,
                                        gfx::Size size = kFrameSize) {
    auto frame = VideoFrame::CreateZeroInitializedFrame(
        PIXEL_FORMAT_NV12, size, gfx::Rect(size), size, timestamp);
    frame->set_color_space(color_space);
    return frame;
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  testing::NiceMock<MockVideoEncodeAcceleratorClient> client_;
  Microsoft::WRL::ComPtr<FakeMFTransform> fake_encoder_;
  Microsoft::WRL::ComPtr<FakeMFMediaEventGenerator> fake_event_generator_;
  std::unique_ptr<TestMediaFoundationVideoEncodeAccelerator> encoder_;
  std::vector<BitstreamBufferMetadata> outputs_;
  int32_t next_bitstream_buffer_id_ = 0;
  size_t required_bitstream_buffer_size_ = 64;
};

class MediaFoundationVideoEncodeAcceleratorColorSpaceTest
    : public MediaFoundationVideoEncodeAcceleratorFakeMftTest {};

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       SetsInitialColorSpaceAndDrainsBeforeMidStreamChange) {
  SetUpEncoder(DriverVendor::kAMD);

  const gfx::ColorSpace kRec601 = gfx::ColorSpace::CreateREC601();
  const gfx::ColorSpace kFullRangeSrgbYuv(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL);

  // First frame sets the initial color space by restarting streaming without
  // issuing a drain (no frames are in flight yet).
  encoder_->Encode(CreateFrame(base::Microseconds(0), kRec601), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(
      fake_encoder_->events,
      testing::ElementsAre("end_of_stream", "end_streaming", "set_input_null",
                           "set_output_null", "set_output", "set_input",
                           "begin_streaming", "start_of_stream"));
  ExpectMediaTypeColorValues(
      fake_encoder_->current_output_type.Get(), MFVideoPrimaries_SMPTE170M,
      MFVideoTransFunc_709, MFVideoTransferMatrix_BT601, MFNominalRange_16_235);
  ExpectMediaTypeColorValues(
      fake_encoder_->current_input_type.Get(), MFVideoPrimaries_SMPTE170M,
      MFVideoTransFunc_709, MFVideoTransferMatrix_BT601, MFNominalRange_16_235);

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:0"));

  // Same color space feeds immediately without draining or restarting.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kRec601), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:16666"));

  // Changing to full-range BT.709/sRGB drains in-flight frames first rather
  // than mutating the media types mid-stream.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(33332), kFullRangeSrgbYuv),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("drain"));

  // Additional frames and Flush() arriving during the color space drain are
  // queued and completed after the new color space is applied.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(49998), kFullRangeSrgbYuv),
                   false);
  base::test::TestFuture<bool> flush_future;
  encoder_->Flush(flush_future.GetCallback());
  EXPECT_FALSE(flush_future.IsReady());

  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  ASSERT_EQ(outputs_.size(), 2u);
  EXPECT_EQ(outputs_[0].timestamp, base::Microseconds(0));
  EXPECT_EQ(outputs_[0].encoded_color_space, kRec601);
  EXPECT_EQ(outputs_[1].timestamp, base::Microseconds(16666));
  EXPECT_EQ(outputs_[1].encoded_color_space, kRec601);

  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  EXPECT_FALSE(flush_future.IsReady());
  EXPECT_THAT(
      fake_encoder_->events,
      testing::ElementsAre("end_of_stream", "end_streaming", "set_input_null",
                           "set_output_null", "set_output", "set_input",
                           "begin_streaming", "start_of_stream"));
  ExpectMediaTypeColorValues(fake_encoder_->current_output_type.Get(),
                             MFVideoPrimaries_BT709, MFVideoTransFunc_sRGB,
                             MFVideoTransferMatrix_BT709, MFNominalRange_0_255);
  ExpectMediaTypeColorValues(fake_encoder_->current_input_type.Get(),
                             MFVideoPrimaries_BT709, MFVideoTransFunc_sRGB,
                             MFVideoTransferMatrix_BT709, MFNominalRange_0_255);

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:33332"));

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:49998", "drain"));

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("start_of_stream"));
  EXPECT_TRUE(flush_future.Get());

  ASSERT_EQ(outputs_.size(), 4u);
  EXPECT_EQ(outputs_[2].timestamp, base::Microseconds(33332));
  EXPECT_EQ(outputs_[2].encoded_color_space, kFullRangeSrgbYuv);
  EXPECT_EQ(outputs_[3].timestamp, base::Microseconds(49998));
  EXPECT_EQ(outputs_[3].encoded_color_space, kFullRangeSrgbYuv);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       RestoresPreviousMediaTypesWhenColorSpaceRejected) {
  SetUpEncoder(DriverVendor::kAMD);

  const gfx::ColorSpace kRec709 = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace kFullRangeSrgbYuv(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL);

  encoder_->Encode(CreateFrame(base::Microseconds(0), kRec709), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);

  fake_encoder_->reject_full_range_input = true;
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kFullRangeSrgbYuv),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("drain"));

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("end_of_stream", "end_streaming",
                                   "set_input_null", "set_output_null",
                                   "set_output", "set_input_rejected",
                                   "set_output_null", "set_output", "set_input",
                                   "begin_streaming", "start_of_stream"));
  ExpectMediaTypeColorValues(
      fake_encoder_->current_output_type.Get(), MFVideoPrimaries_BT709,
      MFVideoTransFunc_709, MFVideoTransferMatrix_BT709, MFNominalRange_16_235);
  ExpectMediaTypeColorValues(
      fake_encoder_->current_input_type.Get(), MFVideoPrimaries_BT709,
      MFVideoTransFunc_709, MFVideoTransferMatrix_BT709, MFNominalRange_16_235);

  // Subsequent frames with the rejected color space encode without retrying.
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:16666"));

  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(33332), kFullRangeSrgbYuv),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:33332"));
}

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       SkipsRedundantDrainAfterClientFlushAndFlushesIntel) {
  SetUpEncoder(DriverVendor::kIntel);

  const gfx::ColorSpace kRec709 = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace kFullRangeSrgbYuv(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL);

  encoder_->Encode(CreateFrame(base::Microseconds(0), kRec709), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(
      fake_encoder_->events,
      testing::ElementsAre("flush", "end_of_stream", "end_streaming",
                           "set_input_null", "set_output_null", "set_output",
                           "set_input", "begin_streaming", "start_of_stream"));

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:0"));

  base::test::TestFuture<bool> flush_future;
  encoder_->Flush(flush_future.GetCallback());
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  EXPECT_TRUE(flush_future.Get());

  // After a completed Flush(), no frames are in flight, so changing color space
  // restarts directly without emitting a redundant drain.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kFullRangeSrgbYuv),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(
      fake_encoder_->events,
      testing::ElementsAre("flush", "end_of_stream", "end_streaming",
                           "set_input_null", "set_output_null", "set_output",
                           "set_input", "begin_streaming", "start_of_stream"));
}

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       IgnoresDrainCompleteAfterErrorDuringColorSpaceChange) {
  SetUpEncoder(DriverVendor::kAMD);

  const gfx::ColorSpace kRec709 = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace kFullRangeSrgbYuv(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL);

  encoder_->Encode(CreateFrame(base::Microseconds(0), kRec709), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);

  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kFullRangeSrgbYuv),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("drain"));

  testing::Mock::VerifyAndClearExpectations(&client_);
  EXPECT_CALL(client_, NotifyErrorStatus(_)).Times(1);
  EXPECT_CALL(client_, BitstreamBufferReady(_, _)).Times(0);

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(MEError);
  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  EXPECT_THAT(fake_encoder_->events, testing::IsEmpty());
}

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       HandlesFlushQueuedBeforeColorSpaceChangeFrame) {
  SetUpEncoder(DriverVendor::kAMD);

  const gfx::ColorSpace kRec709 = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace kFullRangeSrgbYuv(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL);

  encoder_->Encode(CreateFrame(base::Microseconds(0), kRec709), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);

  // Queue a color-space-changing frame and Flush() before the next
  // METransformNeedInput so Flush() enters kPreFlushing.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kFullRangeSrgbYuv),
                   false);
  base::test::TestFuture<bool> flush_future;
  encoder_->Flush(flush_future.GetCallback());
  EXPECT_FALSE(flush_future.IsReady());

  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("drain"));

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  EXPECT_FALSE(flush_future.IsReady());
  EXPECT_THAT(
      fake_encoder_->events,
      testing::ElementsAre("end_of_stream", "end_streaming", "set_input_null",
                           "set_output_null", "set_output", "set_input",
                           "begin_streaming", "start_of_stream"));

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(
      fake_encoder_->events,
      testing::ElementsAre("force_keyframe", "process_input:16666", "drain"));

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("start_of_stream"));
  EXPECT_TRUE(flush_future.Get());
}

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       SkipsDiscardPaddingFramesAndForcesKeyframeAfterRestart) {
  SetUpEncoder(DriverVendor::kAMD, /*num_temporal_layers=*/2);

  const gfx::ColorSpace kRec709 = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace kFullRangeSrgbYuv(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL);

  encoder_->Encode(CreateFrame(base::Microseconds(0), kRec709), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:0"));

  // With 2 temporal layers and 1 frame encoded, requesting a keyframe queues a
  // discard_output padding frame ahead of the real frame. After the color space
  // restart, the stale padding frame must be dropped so the real frame gets the
  // post-restart keyframe.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kFullRangeSrgbYuv),
                   /*force_keyframe=*/true);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("drain"));

  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:16666"));

  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::IsEmpty());

  // Direct VEA callers that do not request a keyframe on color space change
  // also get a forced keyframe on the first real frame after restart.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(33332), kRec709),
                   /*force_keyframe=*/false);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("drain"));

  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:33332"));

  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(49998), kRec709),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:49998"));
}

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       SkipsRestartForInvalidAndEquivalentMappedColorSpaces) {
  SetUpEncoder(DriverVendor::kAMD);

  const gfx::ColorSpace kRec709 = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace kEquivalentRec709(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SMPTE170M,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::DERIVED);

  // Invalid color space does not trigger an initial restart.
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("process_input:0"));

  // First valid color space drains the in-flight frame and restarts.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kRec709), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("drain"));
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:16666"));

  // A different gfx::ColorSpace that maps to identical MF color values does not
  // trigger a drain or restart.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(33332), kEquivalentRec709),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:33332"));

  // Subsequent invalid color spaces also avoid restarting.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(49998), gfx::ColorSpace()),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:49998"));
}

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       RespectsKillSwitchFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kMediaFoundationEncodeColorSpace);
  SetUpEncoder(DriverVendor::kAMD);

  const gfx::ColorSpace kRec709 = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace kFullRangeSrgbYuv(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL);

  encoder_->Encode(CreateFrame(base::Microseconds(0), kRec709), false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("process_input:0"));

  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kFullRangeSrgbYuv),
                   false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:16666"));
}

TEST_F(MediaFoundationVideoEncodeAcceleratorColorSpaceTest,
       UpdatesLastFrameKeyframeRequestForVp9AfterRestart) {
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);

  const gfx::ColorSpace kRec709 = gfx::ColorSpace::CreateREC709();
  const gfx::ColorSpace kFullRangeSrgbYuv(
      gfx::ColorSpace::PrimaryID::BT709, gfx::ColorSpace::TransferID::SRGB,
      gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::FULL);

  // Frame 0 is queued with force_keyframe=false, then forced to a keyframe
  // after the initial color space restart while it is the sole queued frame.
  encoder_->Encode(CreateFrame(base::Microseconds(0), kRec709),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:0"));

  // A subsequent VP9 keyframe request must see last_frame_was_keyframe_request_
  // == true and insert a discarded non-keyframe in between.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(16666), kRec709),
                   /*force_keyframe=*/true);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:16666"));
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:16666"));

  // When a non-keyframe is already queued behind the color-space-changing
  // frame, forcing a keyframe on the front frame must not clobber
  // last_frame_was_keyframe_request_ for the trailing frame.
  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(33332), kFullRangeSrgbYuv),
                   /*force_keyframe=*/false);
  encoder_->Encode(CreateFrame(base::Microseconds(49998), kFullRangeSrgbYuv),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::ElementsAre("drain"));

  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:33332"));

  fake_encoder_->events.clear();
  encoder_->Encode(CreateFrame(base::Microseconds(66664), kFullRangeSrgbYuv),
                   /*force_keyframe=*/true);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("process_input:49998"));
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events,
              testing::ElementsAre("force_keyframe", "process_input:66664"));
  fake_encoder_->events.clear();
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  EXPECT_THAT(fake_encoder_->events, testing::IsEmpty());
}

class MediaFoundationVideoEncodeAcceleratorBitrateTest
    : public ::testing::Test {
 protected:
  void ResetEncoder() {
    if (encoder_) {
      encoder_.release()->Destroy();
    }
  }

  void SetUpEncoder(const gfx::Size& frame_size,
                    const Bitrate& bitrate,
                    uint32_t framerate,
                    DriverVendor vendor = DriverVendor::kAMD,
                    VideoCodecProfile profile = H264PROFILE_BASELINE,
                    int num_temporal_layers = 1) {
    ResetEncoder();
    ASSERT_TRUE(InitializeMediaFoundation());
    fake_encoder_ = Microsoft::WRL::Make<FakeMFTransform>();
    fake_event_generator_ = Microsoft::WRL::Make<FakeMFMediaEventGenerator>();

    gpu::GpuDriverBugWorkarounds workarounds;
    if (vendor == DriverVendor::kAMD) {
      // Match gpu_driver_bug_list.json for AMD GPUs (crbug.com/417752242).
      workarounds.disable_h264_accelerator_sw_brc = true;
    }
    encoder_ = std::make_unique<TestMediaFoundationVideoEncodeAccelerator>(
        gpu::GpuPreferences(), workarounds, CHROME_LUID{0, 0});
    encoder_->InitializeForTesting(&client_, std::make_unique<NullMediaLog>(),
                                   frame_size,
                                   /*dxgi_device_manager=*/nullptr);
    encoder_->SetEncoderForTesting(fake_encoder_, fake_event_generator_,
                                   /*input_media_type=*/nullptr,
                                   /*output_media_type=*/nullptr, vendor,
                                   num_temporal_layers, profile);
    EXPECT_CALL(client_, NotifyErrorStatus(_)).Times(0);
    ASSERT_TRUE(encoder_->ConfigureEncoderModesAndParametersForTesting(
        bitrate, framerate, profile));
  }

  void TearDown() override { ResetEncoder(); }

  base::test::SingleThreadTaskEnvironment task_environment_;
  testing::NiceMock<MockVideoEncodeAcceleratorClient> client_;
  Microsoft::WRL::ComPtr<FakeMFTransform> fake_encoder_;
  Microsoft::WRL::ComPtr<FakeMFMediaEventGenerator> fake_event_generator_;
  std::unique_ptr<TestMediaFoundationVideoEncodeAccelerator> encoder_;
};

TEST_F(MediaFoundationVideoEncodeAcceleratorBitrateTest,
       ClampsInitialCbrBitrateForAmd) {
  // Non-16-aligned H.264 uses unaligned dimensions (202*408*3*15 bps).
  constexpr uint32_t kExpected202x408Cap = 202u * 408u * 3u * 15u;
  SetUpEncoder(gfx::Size(202, 408), Bitrate::ConstantBitrate(40'000'000u),
               /*framerate=*/15u, DriverVendor::kAMD, H264PROFILE_BASELINE);
  EXPECT_EQ(fake_encoder_->rate_control_mode,
            static_cast<uint32_t>(eAVEncCommonRateControlMode_CBR));
  EXPECT_EQ(fake_encoder_->mean_bitrate, kExpected202x408Cap);
  ASSERT_NE(fake_encoder_->current_output_type.Get(), nullptr);
  EXPECT_EQ(MFGetAttributeUINT32(fake_encoder_->current_output_type.Get(),
                                 MF_MT_AVG_BITRATE, 0u),
            kExpected202x408Cap);

  // AMD HEVC L1T3 does not use SW BRC and falls back to HMFT CBR.
  constexpr uint32_t kExpected256x128Cap = 256u * 128u * 3u * 1u;
  SetUpEncoder(gfx::Size(256, 128), Bitrate::ConstantBitrate(20'000'000u),
               /*framerate=*/1u, DriverVendor::kAMD, HEVCPROFILE_MAIN,
               /*num_temporal_layers=*/3);
  EXPECT_EQ(fake_encoder_->rate_control_mode,
            static_cast<uint32_t>(eAVEncCommonRateControlMode_CBR));
  EXPECT_EQ(fake_encoder_->mean_bitrate, kExpected256x128Cap);
  ASSERT_NE(fake_encoder_->current_output_type.Get(), nullptr);
  EXPECT_EQ(MFGetAttributeUINT32(fake_encoder_->current_output_type.Get(),
                                 MF_MT_AVG_BITRATE, 0u),
            kExpected256x128Cap);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorBitrateTest,
       DoesNotScaleInitialBitrateByDefaultFramerateForAmdCbr) {
  // Initializing AMD CBR at 15 fps must use the actual framerate rather than
  // the default 30 fps before InitializeInputOutputParameters() runs.
  SetUpEncoder(gfx::Size(1280, 720), Bitrate::ConstantBitrate(5'000'000u),
               /*framerate=*/15u, DriverVendor::kAMD, H264PROFILE_BASELINE);
  EXPECT_EQ(fake_encoder_->mean_bitrate, 5'000'000u);
  ASSERT_NE(fake_encoder_->current_output_type.Get(), nullptr);
  EXPECT_EQ(MFGetAttributeUINT32(fake_encoder_->current_output_type.Get(),
                                 MF_MT_AVG_BITRATE, 0u),
            5'000'000u);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorBitrateTest,
       ClampsDynamicFramerateDropForAmdCbr) {
  SetUpEncoder(gfx::Size(176, 144), Bitrate::ConstantBitrate(1'000'000u),
               /*framerate=*/30u, DriverVendor::kAMD, H264PROFILE_BASELINE);
  EXPECT_EQ(fake_encoder_->mean_bitrate, 1'000'000u);

  // Dropping from 30 fps to 1 fps scales the MFT bitrate by 30x (30 Mbps),
  // which must be clamped to the 176x144 3 bpp cap at configured 30 fps.
  constexpr uint32_t kExpectedCap = 176u * 144u * 3u * 30u;
  encoder_->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(1'000'000u),
      /*framerate=*/1u, std::nullopt);
  EXPECT_EQ(fake_encoder_->mean_bitrate, kExpectedCap);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorBitrateTest,
       ClampsAndRestoresBitrateOnFrameSizeChangeForAmdCbr) {
  SetUpEncoder(gfx::Size(1920, 1080), Bitrate::ConstantBitrate(20'000'000u),
               /*framerate=*/30u, DriverVendor::kAMD, H264PROFILE_BASELINE);
  EXPECT_EQ(fake_encoder_->mean_bitrate, 20'000'000u);

  // Shrinking to 128x128 must clamp both MF_MT_AVG_BITRATE and
  // CODECAPI_AVEncCommonMeanBitRate.
  constexpr uint32_t kExpected128x128Cap = 128u * 128u * 3u * 30u;
  encoder_->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(20'000'000u), /*framerate=*/30u,
      gfx::Size(128, 128));
  EXPECT_EQ(fake_encoder_->mean_bitrate, kExpected128x128Cap);
  ASSERT_NE(fake_encoder_->current_output_type.Get(), nullptr);
  EXPECT_EQ(MFGetAttributeUINT32(fake_encoder_->current_output_type.Get(),
                                 MF_MT_AVG_BITRATE, 0u),
            kExpected128x128Cap);

  // Growing back to 1080p restores the full requested bitrate.
  encoder_->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(20'000'000u), /*framerate=*/30u,
      gfx::Size(1920, 1080));
  EXPECT_EQ(fake_encoder_->mean_bitrate, 20'000'000u);
  ASSERT_NE(fake_encoder_->current_output_type.Get(), nullptr);
  EXPECT_EQ(MFGetAttributeUINT32(fake_encoder_->current_output_type.Get(),
                                 MF_MT_AVG_BITRATE, 0u),
            20'000'000u);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorBitrateTest,
       DoesNotClampVbrOrNonAmdOrSwBrc) {
  // AMD VBR is not clamped even when peak exceeds the 3 bpp cap
  // (640*480*3*30 = 27,648,000 bps).
  SetUpEncoder(gfx::Size(640, 480),
               Bitrate::VariableBitrate(5'000'000u, 120'000'000u),
               /*framerate=*/30u, DriverVendor::kAMD, H264PROFILE_BASELINE);
  EXPECT_EQ(fake_encoder_->mean_bitrate, 5'000'000u);
  EXPECT_EQ(fake_encoder_->max_bitrate, 120'000'000u);

  // Non-AMD CBR without SW BRC (L1T3) is not clamped (202*408*3*30 =
  // 7,417,440 bps).
  SetUpEncoder(gfx::Size(202, 408), Bitrate::ConstantBitrate(40'000'000u),
               /*framerate=*/30u, DriverVendor::kIntel, H264PROFILE_BASELINE,
               /*num_temporal_layers=*/3);
  EXPECT_EQ(fake_encoder_->rate_control_mode,
            static_cast<uint32_t>(eAVEncCommonRateControlMode_CBR));
  EXPECT_EQ(fake_encoder_->mean_bitrate, 40'000'000u);

  // AMD CBR with SW BRC active (e.g. VP9) runs in Quality mode and must not
  // configure or clamp HMFT bitrate, including across frame size changes.
  SetUpEncoder(gfx::Size(1920, 1080), Bitrate::ConstantBitrate(20'000'000u),
               /*framerate=*/30u, DriverVendor::kAMD, VP9PROFILE_PROFILE0);
  EXPECT_EQ(fake_encoder_->rate_control_mode,
            static_cast<uint32_t>(eAVEncCommonRateControlMode_Quality));
  EXPECT_EQ(fake_encoder_->mean_bitrate, std::nullopt);
  ASSERT_NE(fake_encoder_->current_output_type.Get(), nullptr);
  EXPECT_EQ(MFGetAttributeUINT32(fake_encoder_->current_output_type.Get(),
                                 MF_MT_AVG_BITRATE, 0u),
            0u);

  encoder_->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(20'000'000u), /*framerate=*/30u,
      gfx::Size(128, 128));
  EXPECT_EQ(fake_encoder_->mean_bitrate, std::nullopt);
  ASSERT_NE(fake_encoder_->current_output_type.Get(), nullptr);
  EXPECT_EQ(MFGetAttributeUINT32(fake_encoder_->current_output_type.Get(),
                                 MF_MT_AVG_BITRATE, 0u),
            0u);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorBitrateTest,
       Avoids32BitOverflowForAmdCbr) {
  SetUpEncoder(gfx::Size(1920, 1080), Bitrate::ConstantBitrate(150'000'000u),
               /*framerate=*/30u, DriverVendor::kAMD, H264PROFILE_BASELINE);
  EXPECT_EQ(fake_encoder_->mean_bitrate, 150'000'000u);

  // 150,000,000 * 30 exceeds UINT32_MAX; 64-bit arithmetic yields 180 Mbps
  // (below the 1080p 3 bpp cap of 1920*1080*3*30 = 186,624,000 bps).
  encoder_->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(150'000'000u), /*framerate=*/25u, std::nullopt);
  EXPECT_EQ(fake_encoder_->mean_bitrate, 180'000'000u);

  // Dropping further to 1 fps exceeds the 1080p 3 bpp cap and clamps.
  constexpr uint32_t kExpected1080pCap = 1920u * 1080u * 3u * 30u;
  encoder_->RequestEncodingParametersChange(
      Bitrate::ConstantBitrate(150'000'000u), /*framerate=*/1u, std::nullopt);
  EXPECT_EQ(fake_encoder_->mean_bitrate, kExpected1080pCap);
}

class MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest
    : public MediaFoundationVideoEncodeAcceleratorFakeMftTest {};

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       UnsolicitedDeltaCountedOnDestruction) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  // Frame 0: implicit first frame with CleanPoint=0.
  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 1: delta with unsolicited CleanPoint=1 -> counted (+1).
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  histogram_tester.ExpectTotalCount(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 0);
  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 1, 1);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       ImplicitFirstFrameExcluded) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  // Frame 0: implicit first frame with CleanPoint=1 -> excluded.
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 1: normal delta with CleanPoint=0 -> establishes session denominator.
  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 0, 1);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       RequestedKeyFrameExcluded) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  // Frame 0: implicit first frame with CleanPoint=0.
  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 1: normal delta with CleanPoint=0 -> establishes session denominator.
  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 2: requested keyframe with CleanPoint=1 -> excluded.
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(66666), gfx::ColorSpace()),
                   /*force_keyframe=*/true);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 0, 1);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       DiscardedSeparatorCleanPointCounted) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  // Frame 0: implicit first frame with CleanPoint=0.
  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 1: requested keyframe with CleanPoint=0 so the next keyframe request
  // triggers VP9 consecutive-keyframe separator insertion.
  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/true);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 2: consecutive VP9 keyframe request inserts a discarded non-keyframe
  // separator ahead of the real keyframe. Only the discarded separator emits
  // CleanPoint=1 -> counted (+1).
  fake_encoder_->output_clean_points.push_back(true);
  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(66666), gfx::ColorSpace()),
                   /*force_keyframe=*/true);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 1, 1);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       PeriodicGopCleanRecordsZero) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0, /*num_bitstream_buffers=*/4);
  encoder_->set_gop_length_for_testing(3);

  // Clean session: frames 0 and 3 are periodic keyframes, frames 1 and 2 are
  // deltas with CleanPoint=0 -> records 0.
  for (int i = 0; i < 4; ++i) {
    fake_encoder_->output_clean_points.push_back(i % 3 == 0);
    encoder_->Encode(
        CreateFrame(base::Microseconds(i * 33333), gfx::ColorSpace()),
        /*force_keyframe=*/false);
    encoder_->TriggerMediaEventForTesting(METransformNeedInput);
    encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  }
  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 0, 1);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       PeriodicGopUnsolicitedDeltaRecordsOne) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0, /*num_bitstream_buffers=*/4);
  encoder_->set_gop_length_for_testing(3);

  // Unsolicited CleanPoint=1 on a non-periodic delta (frame 2) is counted (+1)
  // while periodic keyframes (frames 0 and 3) are excluded.
  for (int i = 0; i < 4; ++i) {
    fake_encoder_->output_clean_points.push_back(i % 3 == 0 || i == 2);
    encoder_->Encode(
        CreateFrame(base::Microseconds(i * 33333), gfx::ColorSpace()),
        /*force_keyframe=*/false);
    encoder_->TriggerMediaEventForTesting(METransformNeedInput);
    encoder_->TriggerMediaEventForTesting(METransformHaveOutput);
  }
  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 1, 1);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       KeyframeOnlySessionRecordsNoSample) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  // Implicit initial frame and explicit keyframe only -> no non-keyframe
  // outputs, so no histogram sample is recorded.
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/true);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectTotalCount(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 0);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       NonIntelVp9RecordsNoSample) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kAMD, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectTotalCount(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 0);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       IntelNonVp9RecordsNoSample) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               H264PROFILE_BASELINE);
  encoder_->set_gop_length_for_testing(0);

  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectTotalCount(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 0);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       UpdateFrameSizeExcludesPostResizeImplicitKeyFrame) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  // Frame 0 (implicit) and Frame 1 (delta) before resize.
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Trigger UpdateFrameSize() via RequestEncodingParametersChange().
  constexpr gfx::Size kNewSize(128, 128);
  encoder_->RequestEncodingParametersChange(Bitrate::ConstantBitrate(5000000u),
                                            30, kNewSize);
  ProvideBitstreamBuffers(4);

  // Frame 2: post-resize implicit keyframe with force_keyframe=false ->
  // excluded via expect_implicit_keyframe_.
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(
      CreateFrame(base::Microseconds(66666), gfx::ColorSpace(), kNewSize),
      /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 3: later delta with unsolicited CleanPoint=1 -> counted (+1).
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(
      CreateFrame(base::Microseconds(99999), gfx::ColorSpace(), kNewSize),
      /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 1, 1);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       FlushCountsPostFlushCleanPointAsUnsolicited) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  // Frame 0 (implicit) and Frame 1 (delta) before Flush().
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Client Flush() drains and sends MFT_MESSAGE_NOTIFY_START_OF_STREAM without
  // resetting expect_implicit_keyframe_.
  base::test::TestFuture<bool> flush_future;
  encoder_->Flush(flush_future.GetCallback());
  encoder_->TriggerMediaEventForTesting(METransformDrainComplete);
  EXPECT_TRUE(flush_future.Get());

  // CleanPoint=1 on the first non-keyframe-requested frame after Flush() is
  // counted as unsolicited (+1).
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(66666), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 1, 1);
}

TEST_F(MediaFoundationVideoEncodeAcceleratorIntelVp9UmaTest,
       NotAcceptingRetryPreservesImplicitFirstFrame) {
  base::HistogramTester histogram_tester;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0);
  encoder_->set_gop_length_for_testing(0);

  // Reject the first ProcessInput() with MF_E_NOTACCEPTING; retry on the next
  // METransformNeedInput must still treat Frame 0 as the implicit first frame.
  fake_encoder_->reject_next_process_input_count = 1;
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(0), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 1: normal delta establishes the denominator.
  fake_encoder_->output_clean_points.push_back(false);
  encoder_->Encode(CreateFrame(base::Microseconds(33333), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  // Frame 2: unsolicited CleanPoint=1 counted once (expect_implicit_keyframe_
  // cleared after Frame 0 was accepted).
  fake_encoder_->output_clean_points.push_back(true);
  encoder_->Encode(CreateFrame(base::Microseconds(66666), gfx::ColorSpace()),
                   /*force_keyframe=*/false);
  encoder_->TriggerMediaEventForTesting(METransformNeedInput);
  encoder_->TriggerMediaEventForTesting(METransformHaveOutput);

  DestroyEncoder();
  histogram_tester.ExpectUniqueSample(
      "Media.VideoEncode.MFVEA.Intel.VP9.UnsolicitedKeyFrameCount", 1, 1);
}

struct GopNegotiationTestCase {
  const char* name;
  DriverVendor vendor = DriverVendor::kIntel;
  VideoCodecProfile profile = VP9PROFILE_PROFILE0;
  uint32_t gop_length = 3000;
  bool use_large_vp9_hmft_gop_size = true;
  std::vector<std::pair<uint32_t, HRESULT>> set_results;
  std::vector<uint32_t> expected_attempts;
  bool expect_success = true;
};

class MediaFoundationVideoEncodeAcceleratorGopNegotiationTest
    : public MediaFoundationVideoEncodeAcceleratorFakeMftTest,
      public ::testing::WithParamInterface<GopNegotiationTestCase> {};

TEST_P(MediaFoundationVideoEncodeAcceleratorGopNegotiationTest,
       NegotiatesMftGopSize) {
  const GopNegotiationTestCase& tc = GetParam();
  gpu::GpuDriverBugWorkarounds workarounds;
  workarounds.use_large_vp9_hmft_gop_size = tc.use_large_vp9_hmft_gop_size;
  SetUpEncoder(tc.vendor, /*num_temporal_layers=*/1, tc.profile,
               /*num_bitstream_buffers=*/4, workarounds);
  encoder_->set_gop_length_for_testing(tc.gop_length);
  fake_encoder_->gop_size_set_results =
      base::flat_map<uint32_t, HRESULT>(tc.set_results);

  EXPECT_EQ(
      encoder_->ConfigureEncoderModesAndParametersForTesting(
          Bitrate::ConstantBitrate(1'000'000u), /*framerate=*/30u, tc.profile),
      tc.expect_success);
  EXPECT_EQ(fake_encoder_->gop_size_attempts, tc.expected_attempts);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    MediaFoundationVideoEncodeAcceleratorGopNegotiationTest,
    ::testing::Values(
        GopNegotiationTestCase{
            .name = "SetsMaxGopSize",
            .expected_attempts = {65520},
        },
        GopNegotiationTestCase{
            .name = "RejectedMaxGopFallsBackToGopLength",
            .set_results = {{65520, E_INVALIDARG}},
            .expected_attempts = {65520, 3000},
        },
        GopNegotiationTestCase{
            .name = "SFalseMaxGopFallsBackToGopLength",
            .set_results = {{65520, S_FALSE}},
            .expected_attempts = {65520, 3000},
        },
        GopNegotiationTestCase{
            .name = "MaxAndFallbackRejectedReturnsFalse",
            .set_results = {{65520, E_INVALIDARG}, {3000, E_INVALIDARG}},
            .expected_attempts = {65520, 3000},
            .expect_success = false,
        },
        GopNegotiationTestCase{
            .name = "ZeroGopPassesThrough",
            .gop_length = 0,
            .expected_attempts = {0},
        },
        GopNegotiationTestCase{
            .name = "GopAtMaxPassesThrough",
            .gop_length = 65520,
            .set_results = {{65520, E_INVALIDARG}},
            .expected_attempts = {65520},
            .expect_success = false,
        },
        GopNegotiationTestCase{
            .name = "GopAboveMaxPassesThrough",
            .gop_length = 70000,
            .expected_attempts = {70000},
        },
        GopNegotiationTestCase{
            .name = "WorkaroundDisabledUsesBaselineGop",
            .use_large_vp9_hmft_gop_size = false,
            .expected_attempts = {3000},
        },
        GopNegotiationTestCase{
            .name = "NonIntelVp9UsesBaselineGop",
            .vendor = DriverVendor::kAMD,
            .profile = VP9PROFILE_PROFILE0,
            .expected_attempts = {3000},
        },
        GopNegotiationTestCase{
            .name = "IntelH264UsesBaselineGop",
            .vendor = DriverVendor::kIntel,
            .profile = H264PROFILE_BASELINE,
            .expected_attempts = {3000},
        }),
    [](const ::testing::TestParamInfo<GopNegotiationTestCase>& info) {
      return info.param.name;
    });

TEST_F(MediaFoundationVideoEncodeAcceleratorFakeMftTest,
       GopNegotiationRespectsKillSwitchFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kMediaFoundationIntelVp9LargeGopForSoftwareControl);
  gpu::GpuDriverBugWorkarounds workarounds;
  workarounds.use_large_vp9_hmft_gop_size = true;
  SetUpEncoder(DriverVendor::kIntel, /*num_temporal_layers=*/1,
               VP9PROFILE_PROFILE0, /*num_bitstream_buffers=*/4, workarounds);
  encoder_->set_gop_length_for_testing(3000);

  EXPECT_TRUE(encoder_->ConfigureEncoderModesAndParametersForTesting(
      Bitrate::ConstantBitrate(1'000'000u), /*framerate=*/30u,
      VP9PROFILE_PROFILE0));
  EXPECT_THAT(fake_encoder_->gop_size_attempts, testing::ElementsAre(3000));
}

}  // namespace media
