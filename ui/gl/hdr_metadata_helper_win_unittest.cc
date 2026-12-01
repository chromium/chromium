// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gl/hdr_metadata_helper_win.h"

#include <cstdint>

#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/mock_callback.h"
#include "media/base/win/d3d11_mocks.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::DoAll;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SetArgPointee;

namespace gl {

class HDRMetadataHelperWinTest : public ::testing::Test {
 public:
  void SetUp() override { mock_dxgi_factory_ = CreateMockFactory(); }

  Microsoft::WRL::ComPtr<media::DXGIFactory2Mock> CreateMockFactory() {
    auto factory = media::MakeComPtr<NiceMock<media::DXGIFactory2Mock>>();
    ON_CALL(*factory.Get(), EnumAdapters(_, _))
        .WillByDefault(Return(DXGI_ERROR_NOT_FOUND));
    ON_CALL(*factory.Get(), IsCurrent()).WillByDefault(Return(TRUE));
    return factory;
  }

  std::unique_ptr<HDRMetadataHelperWin> CreateHelper() {
    return std::make_unique<HDRMetadataHelperWin>(base::BindRepeating(
        [](Microsoft::WRL::ComPtr<IDXGIFactory1> factory) { return factory; },
        Microsoft::WRL::ComPtr<IDXGIFactory1>(mock_dxgi_factory_)));
  }

  // Adds an adapter that |factory| will enumerate at |adapter_index|.
  Microsoft::WRL::ComPtr<media::DXGIAdapterMock> AddAdapterToFactory(
      media::DXGIFactory2Mock* factory,
      UINT adapter_index) {
    Microsoft::WRL::ComPtr<media::DXGIAdapterMock> dxgi_adapter =
        media::MakeComPtr<NiceMock<media::DXGIAdapterMock>>();

    // By default, the adapter has no outputs.
    ON_CALL(*dxgi_adapter.Get(), EnumOutputs(_, _))
        .WillByDefault(Return(DXGI_ERROR_NOT_FOUND));

    // Make the factory enumerate this adapter.
    ON_CALL(*factory, EnumAdapters(adapter_index, _))
        .WillByDefault(media::SetComPointeeAndReturnOk<1>(dxgi_adapter.Get()));

    mock_dxgi_adapters_.push_back(dxgi_adapter);
    return dxgi_adapter;
  }

  // Adds an adapter that |mock_dxgi_factory_| will enumerate.
  void AddAdapter() {
    AddAdapterToFactory(mock_dxgi_factory_.Get(),
                        static_cast<UINT>(mock_dxgi_adapters_.size()));
  }

  // Adds |desc1| as the 0-th output of |dxgi_adapter|.
  Microsoft::WRL::ComPtr<media::DXGIOutput6Mock> AddOutputToAdapter(
      media::DXGIAdapterMock* dxgi_adapter,
      const DXGI_OUTPUT_DESC1& desc1) {
    // Create a DXGIOutput6 that can return |desc1|.
    Microsoft::WRL::ComPtr<media::DXGIOutput6Mock> output6 =
        media::MakeComPtr<NiceMock<media::DXGIOutput6Mock>>();
    mock_dxgi_output6s_.push_back(output6);
    ON_CALL(*output6.Get(), GetDesc1(_))
        .WillByDefault(DoAll(SetArgPointee<0>(desc1), Return(S_OK)));

    // Tell the adapter to return |output6| as its 0-th output.
    ON_CALL(*dxgi_adapter, EnumOutputs(0, _))
        .WillByDefault(media::SetComPointeeAndReturnOk<1>(output6.Get()));
    return output6;
  }

  // Add |desc1| to the most recent adapter.
  // Note that, for now, this can only be called once, since we only set
  // an expectation for output 0.
  void AddOutput(const DXGI_OUTPUT_DESC1& desc1) {
    auto& dxgi_adapter = mock_dxgi_adapters_[mock_dxgi_adapters_.size() - 1];
    AddOutputToAdapter(dxgi_adapter.Get(), desc1);
  }

  void NotifyOverlayCapsChangedAndWait() {
    base::RunLoop run_loop;
    DirectCompositionOverlayCapsMonitor::GetInstance()
        ->NotifyOverlayCapsChanged();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  Microsoft::WRL::ComPtr<media::DXGIFactory2Mock> mock_dxgi_factory_;
  std::vector<Microsoft::WRL::ComPtr<media::DXGIAdapterMock>>
      mock_dxgi_adapters_;
  std::vector<Microsoft::WRL::ComPtr<media::DXGIOutput6Mock>>
      mock_dxgi_output6s_;
  std::vector<Microsoft::WRL::ComPtr<media::DXGIOutputMock>> mock_dxgi_outputs_;
};

TEST_F(HDRMetadataHelperWinTest, CachesMetadataIfAvailable) {
  // Set up two adapters with one monitor each.
  AddAdapter();
  DXGI_OUTPUT_DESC1 desc{};
  desc.RedPrimary[0] = 0.1;
  // SAFETY: required from Windows API.
  UNSAFE_BUFFERS(desc.RedPrimary[1]) = 0.2;
  desc.GreenPrimary[0] = 0.3;
  UNSAFE_BUFFERS(desc.GreenPrimary[1]) = 0.4;
  desc.BluePrimary[0] = 0.5;
  UNSAFE_BUFFERS(desc.BluePrimary[1]) = 0.6;
  desc.WhitePoint[0] = 0.7;
  UNSAFE_BUFFERS(desc.WhitePoint[1]) = 0.8;
  desc.MinLuminance = 0.9;
  desc.MaxLuminance = 1.0;
  desc.MaxFullFrameLuminance = 100;
  desc.Monitor = static_cast<HMONITOR>(malloc(sizeof(HMONITOR)));
  AddOutput(desc);
  AddAdapter();
  DXGI_OUTPUT_DESC1 desc_second = desc;
  // Make the second one less bright.
  desc_second.RedPrimary[0] = 0.5;
  desc_second.MaxLuminance /= 2.0;
  desc_second.Monitor = static_cast<HMONITOR>(malloc(sizeof(HMONITOR)));
  AddOutput(desc_second);
  auto helper = CreateHelper();
  auto result = helper->GetDisplayMetadata();
  EXPECT_TRUE(result);
  // From MSDN.
  static constexpr int kPrimariesFixedPoint = 50000;
  static constexpr int kMinLuminanceFixedPoint = 10000;
  EXPECT_EQ(result->RedPrimary[0],
            static_cast<int>(desc.RedPrimary[0] * kPrimariesFixedPoint));
  // SAFETY: required from Windows API.
  EXPECT_EQ(UNSAFE_BUFFERS(result->RedPrimary[1]),
            static_cast<int>(UNSAFE_BUFFERS(desc.RedPrimary[1]) *
                             kPrimariesFixedPoint));
  EXPECT_EQ(result->GreenPrimary[0],
            static_cast<int>(desc.GreenPrimary[0] * kPrimariesFixedPoint));
  EXPECT_EQ(UNSAFE_BUFFERS(result->GreenPrimary[1]),
            static_cast<int>(UNSAFE_BUFFERS(desc.GreenPrimary[1]) *
                             kPrimariesFixedPoint));
  EXPECT_EQ(result->BluePrimary[0],
            static_cast<int>(desc.BluePrimary[0] * kPrimariesFixedPoint));
  EXPECT_EQ(UNSAFE_BUFFERS(result->BluePrimary[1]),
            static_cast<int>(UNSAFE_BUFFERS(desc.BluePrimary[1]) *
                             kPrimariesFixedPoint));
  EXPECT_EQ(result->WhitePoint[0],
            static_cast<int>(desc.WhitePoint[0] * kPrimariesFixedPoint));
  EXPECT_EQ(UNSAFE_BUFFERS(result->WhitePoint[1]),
            static_cast<int>(UNSAFE_BUFFERS(desc.WhitePoint[1]) *
                             kPrimariesFixedPoint));
  EXPECT_EQ(result->MaxMasteringLuminance,
            static_cast<unsigned>(desc.MaxLuminance));
  EXPECT_EQ(result->MinMasteringLuminance,
            static_cast<unsigned>(desc.MinLuminance * kMinLuminanceFixedPoint));
  EXPECT_EQ(result->MaxContentLightLevel, desc.MaxFullFrameLuminance);
  EXPECT_EQ(result->MaxFrameAverageLightLevel, desc.MaxFullFrameLuminance);
}

TEST_F(HDRMetadataHelperWinTest, DoesntCacheMetadataIfNotAvailble) {
  // Add an empty adapter.
  AddAdapter();
  auto helper = CreateHelper();
  EXPECT_FALSE(helper->GetDisplayMetadata());
}

TEST_F(HDRMetadataHelperWinTest, RefreshesStaleFactoryOnOverlayCapsChanged) {
  const HMONITOR monitor = reinterpret_cast<HMONITOR>(uintptr_t{1});

  DXGI_OUTPUT_DESC1 initial_desc{};
  initial_desc.MaxLuminance = 1837.0f;
  initial_desc.MaxFullFrameLuminance = 1000.0f;
  initial_desc.Monitor = monitor;
  auto initial_factory = CreateMockFactory();
  auto initial_adapter = AddAdapterToFactory(initial_factory.Get(), 0);
  AddOutputToAdapter(initial_adapter.Get(), initial_desc);

  DXGI_OUTPUT_DESC1 updated_desc{};
  updated_desc.MaxLuminance = 570.0f;
  updated_desc.MaxFullFrameLuminance = 400.0f;
  updated_desc.Monitor = monitor;
  auto refreshed_factory = CreateMockFactory();
  auto refreshed_adapter = AddAdapterToFactory(refreshed_factory.Get(), 0);
  AddOutputToAdapter(refreshed_adapter.Get(), updated_desc);

  base::MockCallback<HDRMetadataHelperWin::CreateDXGIFactoryCallback>
      create_factory_cb;
  EXPECT_CALL(create_factory_cb, Run())
      .WillOnce(Return(Microsoft::WRL::ComPtr<IDXGIFactory1>(initial_factory)))
      .WillOnce(
          Return(Microsoft::WRL::ComPtr<IDXGIFactory1>(refreshed_factory)));

  auto helper = std::make_unique<HDRMetadataHelperWin>(create_factory_cb.Get());

  auto result = helper->GetDisplayMetadata();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->MaxMasteringLuminance, 1837u);
  EXPECT_EQ(result->MaxContentLightLevel, 1000u);

  // Mark the initial factory as stale and trigger an overlay caps change
  // notification (as happens on display metric / HDR slider changes).
  EXPECT_CALL(*initial_factory.Get(), IsCurrent()).WillOnce(Return(FALSE));
  NotifyOverlayCapsChangedAndWait();

  result = helper->GetDisplayMetadata();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->MaxMasteringLuminance, 570u);
  EXPECT_EQ(result->MaxContentLightLevel, 400u);
}

TEST_F(HDRMetadataHelperWinTest, ReusesCurrentFactoryOnOverlayCapsChanged) {
  const HMONITOR monitor = reinterpret_cast<HMONITOR>(uintptr_t{1});

  DXGI_OUTPUT_DESC1 initial_desc{};
  initial_desc.MaxLuminance = 1000.0f;
  initial_desc.Monitor = monitor;
  auto factory = CreateMockFactory();
  auto adapter = AddAdapterToFactory(factory.Get(), 0);
  auto output6 = AddOutputToAdapter(adapter.Get(), initial_desc);

  base::MockCallback<HDRMetadataHelperWin::CreateDXGIFactoryCallback>
      create_factory_cb;
  EXPECT_CALL(create_factory_cb, Run())
      .WillOnce(Return(Microsoft::WRL::ComPtr<IDXGIFactory1>(factory)));

  auto helper = std::make_unique<HDRMetadataHelperWin>(create_factory_cb.Get());

  auto result = helper->GetDisplayMetadata();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->MaxMasteringLuminance, 1000u);

  // Factory remains current; updating metadata should reuse it without
  // recreating the factory.
  DXGI_OUTPUT_DESC1 updated_desc = initial_desc;
  updated_desc.MaxLuminance = 800.0f;
  ON_CALL(*output6.Get(), GetDesc1(_))
      .WillByDefault(DoAll(SetArgPointee<0>(updated_desc), Return(S_OK)));

  EXPECT_CALL(*factory.Get(), IsCurrent()).WillOnce(Return(TRUE));
  NotifyOverlayCapsChangedAndWait();

  result = helper->GetDisplayMetadata();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->MaxMasteringLuminance, 800u);
}

TEST_F(HDRMetadataHelperWinTest, HandlesFactoryRecreationFailureAndRecovers) {
  const HMONITOR monitor = reinterpret_cast<HMONITOR>(uintptr_t{1});

  DXGI_OUTPUT_DESC1 initial_desc{};
  initial_desc.MaxLuminance = 1000.0f;
  initial_desc.Monitor = monitor;
  auto initial_factory = CreateMockFactory();
  auto initial_adapter = AddAdapterToFactory(initial_factory.Get(), 0);
  AddOutputToAdapter(initial_adapter.Get(), initial_desc);

  DXGI_OUTPUT_DESC1 recovered_desc{};
  recovered_desc.MaxLuminance = 600.0f;
  recovered_desc.Monitor = monitor;
  auto recovered_factory = CreateMockFactory();
  auto recovered_adapter = AddAdapterToFactory(recovered_factory.Get(), 0);
  AddOutputToAdapter(recovered_adapter.Get(), recovered_desc);

  base::MockCallback<HDRMetadataHelperWin::CreateDXGIFactoryCallback>
      create_factory_cb;
  EXPECT_CALL(create_factory_cb, Run())
      .WillOnce(Return(Microsoft::WRL::ComPtr<IDXGIFactory1>(initial_factory)))
      .WillOnce(Return(Microsoft::WRL::ComPtr<IDXGIFactory1>()))
      .WillOnce(
          Return(Microsoft::WRL::ComPtr<IDXGIFactory1>(recovered_factory)));

  auto helper = std::make_unique<HDRMetadataHelperWin>(create_factory_cb.Get());
  ASSERT_TRUE(helper->GetDisplayMetadata().has_value());

  // When the factory becomes stale and recreation fails, stale metadata is
  // cleared instead of retained.
  EXPECT_CALL(*initial_factory.Get(), IsCurrent()).WillOnce(Return(FALSE));
  helper->UpdateDisplayMetadata();
  EXPECT_FALSE(helper->GetDisplayMetadata().has_value());

  // Subsequent updates retry creating a factory and recover.
  helper->UpdateDisplayMetadata();
  auto result = helper->GetDisplayMetadata();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->MaxMasteringLuminance, 600u);
}

}  // namespace gl
