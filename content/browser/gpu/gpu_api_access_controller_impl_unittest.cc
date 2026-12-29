// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/gpu/gpu_api_access_controller_impl.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "content/public/browser/permission_request_description.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_permission_controller.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "gpu/config/gpu_driver_bug_workaround_type.h"
#include "gpu/config/gpu_feature_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {
namespace {

using ::testing::_;
using ::testing::Return;

class GpuApiAccessControllerImplTest : public RenderViewHostTestHarness {
 public:
  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    auto mock_permission_controller =
        std::make_unique<testing::StrictMock<MockPermissionController>>();
    mock_permission_controller_ = mock_permission_controller.get();
    static_cast<TestBrowserContext*>(browser_context())
        ->SetPermissionControllerForTesting(
            std::move(mock_permission_controller));
    NavigateAndCommit(GURL("https://example.com"));
  }

  void TearDown() override {
    mock_permission_controller_ = nullptr;
    RenderViewHostTestHarness::TearDown();
  }

 protected:
  GpuApiAccessControllerImpl::GpuFeatureInfoProvider MakeProvider() {
    return base::BindRepeating(
        [](gpu::GpuFeatureInfo* info,
           GpuDataManagerImpl::GpuFeatureInfoCallback callback) {
          std::move(callback).Run(*info);
        },
        base::Unretained(&gpu_feature_info_));
  }

  bool RequestAccessForFrame() {
    GpuApiAccessControllerImpl controller(main_rfh()->GetGlobalId(),
                                          MakeProvider());
    base::test::TestFuture<bool> future;
    controller.RequestWebGpuAccess(future.GetCallback());
    return future.Get();
  }

  bool RequestAccessForWorker() {
    GpuApiAccessControllerImpl controller(
        GpuApiAccessControllerImpl::WorkerContext{
            main_rfh()->GetProcess()->GetID(),
            url::Origin::Create(GURL("https://example.com"))},
        MakeProvider());
    base::test::TestFuture<bool> future;
    controller.RequestWebGpuAccess(future.GetCallback());
    return future.Get();
  }

  raw_ptr<testing::StrictMock<MockPermissionController>>
      mock_permission_controller_ = nullptr;
  gpu::GpuFeatureInfo gpu_feature_info_;
};

TEST_F(GpuApiAccessControllerImplTest,
       AllowedWhenFeatureAndWorkaroundDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGpuApiPermission);

  EXPECT_TRUE(RequestAccessForFrame());
  EXPECT_TRUE(RequestAccessForWorker());
}

TEST_F(GpuApiAccessControllerImplTest,
       FrameAllowedWhenWorkaroundEnabledAndPermissionGranted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGpuApiPermission);
  gpu_feature_info_.enabled_gpu_driver_bug_workarounds.push_back(
      gpu::REQUIRE_GPU_API_PERMISSION);

  EXPECT_CALL(*mock_permission_controller_,
              RequestPermissionFromCurrentDocument(main_rfh(), _, _))
      .WillOnce([](RenderFrameHost*, PermissionRequestDescription desc,
                   base::OnceCallback<void(PermissionResult)> callback) {
        ASSERT_EQ(desc.permissions.size(), 1u);
        EXPECT_EQ(desc.permissions[0]->name, blink::mojom::PermissionName::GPU);
        std::move(callback).Run(
            PermissionResult(blink::mojom::PermissionStatus::GRANTED));
      });

  EXPECT_TRUE(RequestAccessForFrame());
}

TEST_F(GpuApiAccessControllerImplTest,
       FrameBlockedWhenWorkaroundEnabledAndPermissionDenied) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGpuApiPermission);
  gpu_feature_info_.enabled_gpu_driver_bug_workarounds.push_back(
      gpu::REQUIRE_GPU_API_PERMISSION);

  EXPECT_CALL(*mock_permission_controller_,
              RequestPermissionFromCurrentDocument(main_rfh(), _, _))
      .WillOnce([](RenderFrameHost*, PermissionRequestDescription desc,
                   base::OnceCallback<void(PermissionResult)> callback) {
        ASSERT_EQ(desc.permissions.size(), 1u);
        EXPECT_EQ(desc.permissions[0]->name, blink::mojom::PermissionName::GPU);
        std::move(callback).Run(
            PermissionResult(blink::mojom::PermissionStatus::DENIED));
      });

  EXPECT_FALSE(RequestAccessForFrame());
}

TEST_F(GpuApiAccessControllerImplTest,
       FrameChecksPermissionWhenFeatureFlagEnabled) {
  base::test::ScopedFeatureList feature_list(features::kGpuApiPermission);

  EXPECT_CALL(*mock_permission_controller_,
              RequestPermissionFromCurrentDocument(main_rfh(), _, _))
      .WillOnce([](RenderFrameHost*, PermissionRequestDescription,
                   base::OnceCallback<void(PermissionResult)> callback) {
        std::move(callback).Run(
            PermissionResult(blink::mojom::PermissionStatus::DENIED));
      });

  EXPECT_FALSE(RequestAccessForFrame());
}

TEST_F(GpuApiAccessControllerImplTest,
       AllowedWhenFeatureEnabledButWebGpuParamFalse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGpuApiPermission,
      {{features::kGpuApiPermissionWebGPU.name, "false"}});

  EXPECT_TRUE(RequestAccessForFrame());
  EXPECT_TRUE(RequestAccessForWorker());
}

TEST_F(GpuApiAccessControllerImplTest,
       WorkaroundStillGatesWhenWebGpuParamFalse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGpuApiPermission,
      {{features::kGpuApiPermissionWebGPU.name, "false"}});
  gpu_feature_info_.enabled_gpu_driver_bug_workarounds.push_back(
      gpu::REQUIRE_GPU_API_PERMISSION);

  EXPECT_CALL(*mock_permission_controller_,
              RequestPermissionFromCurrentDocument(main_rfh(), _, _))
      .WillOnce([](RenderFrameHost*, PermissionRequestDescription,
                   base::OnceCallback<void(PermissionResult)> callback) {
        std::move(callback).Run(
            PermissionResult(blink::mojom::PermissionStatus::DENIED));
      });
  EXPECT_FALSE(RequestAccessForFrame());

  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  EXPECT_CALL(*mock_permission_controller_,
              GetPermissionStatusForWorker(_, main_rfh()->GetProcess(), origin))
      .WillOnce(Return(blink::mojom::PermissionStatus::DENIED));
  EXPECT_FALSE(RequestAccessForWorker());
}

TEST_F(GpuApiAccessControllerImplTest,
       WorkerChecksPermissionStatusWhenGatingActive) {
  base::test::ScopedFeatureList feature_list(features::kGpuApiPermission);
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));

  EXPECT_CALL(*mock_permission_controller_,
              GetPermissionStatusForWorker(_, main_rfh()->GetProcess(), origin))
      .WillOnce(Return(blink::mojom::PermissionStatus::GRANTED))
      .WillOnce(Return(blink::mojom::PermissionStatus::DENIED));

  EXPECT_TRUE(RequestAccessForWorker());
  EXPECT_FALSE(RequestAccessForWorker());
}

TEST_F(GpuApiAccessControllerImplTest,
       FrameBlockedWhenFrameDestroyedBeforeGpuFeatureInfoArrives) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGpuApiPermission);

  GpuDataManagerImpl::GpuFeatureInfoCallback pending_cb;
  GpuApiAccessControllerImpl controller(
      GlobalRenderFrameHostId(),
      base::BindRepeating(
          [](GpuDataManagerImpl::GpuFeatureInfoCallback* out,
             GpuDataManagerImpl::GpuFeatureInfoCallback cb) {
            *out = std::move(cb);
          },
          &pending_cb));

  base::test::TestFuture<bool> future;
  controller.RequestWebGpuAccess(future.GetCallback());
  ASSERT_TRUE(pending_cb);

  gpu::GpuFeatureInfo info;
  info.enabled_gpu_driver_bug_workarounds.push_back(
      gpu::REQUIRE_GPU_API_PERMISSION);
  std::move(pending_cb).Run(info);

  EXPECT_FALSE(future.Get());
}

}  // namespace
}  // namespace content
