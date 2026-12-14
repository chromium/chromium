// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/delegated_frame_host.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "cc/trees/commit_state.h"
#include "cc/trees/layer_tree_host.h"
#include "components/viz/client/frame_evictor.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "components/viz/common/surfaces/surface_range.h"
#include "components/viz/test/test_frame_sink_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_image_transport_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_solid_color.h"
#include "ui/compositor/layer_surface.h"
#include "ui/compositor/test/test_context_factories.h"

namespace content {

namespace {

class CapturingFrameSinkManager : public viz::TestFrameSinkManagerImpl {
 public:
  void EvictSurfaces(const std::vector<viz::SurfaceId>& surface_ids) override {
    last_evicted_surface_ids_ = surface_ids;
  }

  void RequestCopyOfOutput(const viz::SurfaceId& surface_id,
                           std::unique_ptr<viz::CopyOutputRequest> request,
                           bool capture_exact_surface_id,
                           base::TimeDelta timeout) override {
    last_request_is_secure_ = request->is_secure();
    last_request_surface_id_ = surface_id;
  }

  std::optional<bool> TakeLastRequestIsSecure() {
    return std::exchange(last_request_is_secure_, std::nullopt);
  }

  std::optional<viz::SurfaceId> TakeLastRequestSurfaceId() {
    return std::exchange(last_request_surface_id_, std::nullopt);
  }

  std::vector<viz::SurfaceId> TakeLastEvictedSurfaceIds() {
    return std::exchange(last_evicted_surface_ids_, {});
  }

 private:
  std::optional<bool> last_request_is_secure_;
  std::optional<viz::SurfaceId> last_request_surface_id_;
  std::vector<viz::SurfaceId> last_evicted_surface_ids_;
};

class CapturingImageTransportFactory : public TestImageTransportFactory {
 public:
  CapturingImageTransportFactory() {
    host_frame_sink_manager_.SetLocalManager(&frame_sink_manager_);
  }

  viz::HostFrameSinkManager* GetHostFrameSinkManager() override {
    return &host_frame_sink_manager_;
  }

  CapturingFrameSinkManager& frame_sink_manager() {
    return frame_sink_manager_;
  }

 private:
  CapturingFrameSinkManager frame_sink_manager_;
  viz::HostFrameSinkManager host_frame_sink_manager_;
};

}  // namespace

class MockDelegatedFrameHostClient : public DelegatedFrameHostClient {
 public:
  MockDelegatedFrameHostClient() = default;
  ~MockDelegatedFrameHostClient() override = default;

  MOCK_METHOD(ui::LayerSurface*,
              GetDelegatedFrameHostLayer,
              (),
              (const, override));
  MOCK_METHOD(bool, DelegatedFrameHostIsVisible, (), (const, override));
  MOCK_METHOD(SkColor, DelegatedFrameHostGetGutterColor, (), (const, override));
  MOCK_METHOD2(OnFrameTokenChanged,
               void(uint32_t frame_token, base::TimeTicks activation_time));
  MOCK_METHOD(float, GetDeviceScaleFactor, (), (const, override));
  MOCK_METHOD0(InvalidateLocalSurfaceIdOnEviction, void());
  MOCK_METHOD(viz::FrameEvictorClient::EvictIds,
              CollectSurfaceIdsForEviction,
              (),
              (override));
  MOCK_METHOD0(ShouldShowStaleContentOnEviction, bool());
};

class DelegatedFrameHostTest : public testing::Test {
 public:
  DelegatedFrameHostTest() = default;
  explicit DelegatedFrameHostTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(enabled_features, disabled_features) {}
  ~DelegatedFrameHostTest() override = default;

  DelegatedFrameHost* delegated_frame_host() {
    return delegated_frame_host_.get();
  }

  ui::Compositor* compositor() { return compositor_.get(); }

  void SetUp() override;

  void TearDown() override {
    if (delegated_frame_host_) {
      delegated_frame_host_->DetachFromCompositor();
    }
    delegated_frame_host_.reset();
    compositor_.reset();
    image_transport_factory_ = nullptr;
    ImageTransportFactory::Terminate();
  }

 protected:
  testing::StrictMock<MockDelegatedFrameHostClient> mock_client_;
  raw_ptr<CapturingImageTransportFactory> image_transport_factory_ = nullptr;

 private:
  // Must be initialized before `task_environment_` (which spawns background
  // threads) and destroyed after it.
  base::test::ScopedFeatureList scoped_feature_list_;
  BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME,
      base::test::TaskEnvironment::ThreadingMode::MULTIPLE_THREADS,
      base::test::TaskEnvironment::MainThreadType::UI};
  std::unique_ptr<DelegatedFrameHost> delegated_frame_host_;
  ui::TestContextFactories context_factory_{/*enable_pixel_output=*/false};
  std::unique_ptr<ui::Compositor> compositor_;
};

void DelegatedFrameHostTest::SetUp() {
  auto factory = std::make_unique<CapturingImageTransportFactory>();
  image_transport_factory_ = factory.get();
  ImageTransportFactory::SetFactory(std::move(factory));
  viz::FrameSinkId frame_sink_id =
      context_factory_.GetContextFactory()->AllocateFrameSinkId();
  compositor_ = std::make_unique<ui::Compositor>(
      frame_sink_id, context_factory_.GetContextFactory(),
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      /*enable_pixel_canvas=*/false);

  EXPECT_CALL(mock_client_, DelegatedFrameHostIsVisible)
      .Times(1)
      .WillOnce(testing::Return(false));
  delegated_frame_host_ = std::make_unique<DelegatedFrameHost>(
      frame_sink_id, &mock_client_, /*should_register_frame_sink_id=*/false);
  delegated_frame_host_->AttachToCompositor(compositor_.get());
}

TEST_F(DelegatedFrameHostTest, NoCopyOutputRequestWithNoValidSurface) {
  auto* dfh = delegated_frame_host();
  EXPECT_FALSE(dfh->CanCopyFromCompositingSurface());

  // Navigating while hidden would not lead to a call to `EmbedSurface` so we
  // should remain unable to perform a copy.
  dfh->DidNavigateMainFramePreCommit();
  dfh->DidNavigate();
  EXPECT_FALSE(dfh->CanCopyFromCompositingSurface());

  // Since we have not called `DelegatedFrameHost::EmbedSurface` we have no
  // valid `viz::Surface` to perform readback for. The callback given to
  // `CopyFromCompositingSurface` is expected to run with an empty `SkBitmap`.
  //
  // `CopyFromCompositingSurface1 creates a
  // `ui::Compositor::ScopedKeepSurfaceAliveCallback` to ensure that we keep the
  // surface alive until the copy completes. This callback is bound on the UI
  // thread. `viz::CopyOutputRequest` tries to use background threadpools for
  // copying. The following will crash on DCHECK builds if we run on the wrong
  // sequence.
  base::RunLoop run_loop;
  dfh->CopyFromCompositingSurface(
      /*src_subrect=*/gfx::Rect(),
      /*output_size=*/gfx::Size(),
      /*is_copy_request_secure=*/false, base::TimeDelta(),
      base::BindOnce(
          [](base::RepeatingClosure quit_closure,
             const content::CopyFromSurfaceResult& result) {
            EXPECT_FALSE(result.has_value());
            quit_closure.Run();
          },
          run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_EQ(
      std::nullopt,
      image_transport_factory_->frame_sink_manager().TakeLastRequestIsSecure());
}

TEST_F(DelegatedFrameHostTest, CopyFromCompositingSurfaceSetsIsSecure) {
  auto* dfh = delegated_frame_host();
  ui::LayerSurface layer;
  EXPECT_CALL(mock_client_, GetDelegatedFrameHostLayer)
      .WillOnce(testing::Return(&layer));
  EXPECT_CALL(mock_client_, DelegatedFrameHostIsVisible)
      .WillOnce(testing::Return(false));

  const viz::LocalSurfaceId local_surface_id(1, 1,
                                             base::UnguessableToken::Create());
  dfh->EmbedSurface(local_surface_id, gfx::Size(100, 100),
                    cc::DeadlinePolicy::UseDefaultDeadline());
  EXPECT_TRUE(dfh->CanCopyFromCompositingSurface());

  for (bool is_secure : {false, true}) {
    base::RunLoop run_loop;
    dfh->CopyFromCompositingSurface(
        /*src_subrect=*/gfx::Rect(),
        /*output_size=*/gfx::Size(),
        /*is_copy_request_secure=*/is_secure, base::TimeDelta(),
        base::BindOnce(
            [](base::RepeatingClosure quit_closure,
               const content::CopyFromSurfaceResult& result) {
              EXPECT_FALSE(result.has_value());
              quit_closure.Run();
            },
            run_loop.QuitClosure()));
    run_loop.Run();
    EXPECT_EQ(is_secure, image_transport_factory_->frame_sink_manager()
                             .TakeLastRequestIsSecure());
  }
}

TEST_F(DelegatedFrameHostTest, ForceSpecifiedDeadline) {
  auto* dfh = delegated_frame_host();
  EXPECT_EQ(std::nullopt, dfh->GetForceSpecifiedDeadlineForTesting());
  dfh->SetForceSpecifiedDeadline(5);
  EXPECT_EQ(5u, dfh->GetForceSpecifiedDeadlineForTesting());
  dfh->SetForceSpecifiedDeadline(std::nullopt);
  EXPECT_EQ(std::nullopt, dfh->GetForceSpecifiedDeadlineForTesting());
}

TEST_F(DelegatedFrameHostTest,
       EvictDelegatedFrameRequestsOldestAcceptableSurfaceAndEvictsOnEmptyCopy) {
  auto* dfh = delegated_frame_host();
  ui::LayerSurface layer;
  EXPECT_CALL(mock_client_, GetDelegatedFrameHostLayer)
      .WillRepeatedly(testing::Return(&layer));
  EXPECT_CALL(mock_client_, DelegatedFrameHostIsVisible)
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(mock_client_, GetDeviceScaleFactor)
      .WillRepeatedly(testing::Return(1.0f));
  EXPECT_CALL(mock_client_, DelegatedFrameHostGetGutterColor)
      .WillRepeatedly(testing::Return(SK_ColorWHITE));
  EXPECT_CALL(mock_client_, ShouldShowStaleContentOnEviction)
      .WillRepeatedly(testing::Return(true));

  const auto embed_token = base::UnguessableToken::Create();
  const viz::LocalSurfaceId active_id(2, 1, embed_token);
  const viz::LocalSurfaceId pending_id(3, 1, embed_token);

  dfh->WasShown(active_id, gfx::Size(100, 100), std::nullopt);
  dfh->DidNavigate();
  dfh->EmbedSurface(pending_id, gfx::Size(100, 100),
                    cc::DeadlinePolicy::UseDefaultDeadline());
  dfh->WasHidden(DelegatedFrameHost::HiddenCause::kOther);

  const viz::SurfaceId current_surface_id = dfh->GetCurrentSurfaceId();
  EXPECT_CALL(mock_client_, CollectSurfaceIdsForEviction)
      .WillRepeatedly([current_surface_id]() {
        viz::FrameEvictorClient::EvictIds evict_ids;
        evict_ids.embedded_ids = {current_surface_id};
        return evict_ids;
      });

  // 1. Start an eviction, then cancel it via `WasShown()` and hide again via
  // `WasHidden()` before the async copy callback runs. The superseded empty
  // copy callback must be ignored and must not evict the newly shown surface.
  EXPECT_TRUE(dfh->HasPrimarySurface());
  static_cast<viz::FrameEvictorClient*>(dfh)->EvictDelegatedFrame(
      {current_surface_id});
  EXPECT_EQ(DelegatedFrameHost::FrameEvictionState::kPendingEvictionRequests,
            dfh->frame_eviction_state());

  std::optional<viz::SurfaceId> requested_surface_id =
      image_transport_factory_->frame_sink_manager().TakeLastRequestSurfaceId();
  ASSERT_TRUE(requested_surface_id.has_value());
  // The requested LocalSurfaceId must be the smallest ID for the current embed
  // token so CompositorFrameSinkSupport::TakeCopyOutputRequests accepts it when
  // `active_id` (2, 1) is the active fallback surface in Viz while `pending_id`
  // (3, 1) has not been submitted yet.
  EXPECT_EQ(viz::SurfaceId(dfh->frame_sink_id(), active_id.ToSmallestId()),
            *requested_surface_id);
  EXPECT_TRUE(
      active_id.IsSameOrNewerThan(requested_surface_id->local_surface_id()));

  dfh->WasShown(pending_id, gfx::Size(100, 100), std::nullopt);
  dfh->WasHidden(DelegatedFrameHost::HiddenCause::kOther);
  EXPECT_EQ(DelegatedFrameHost::FrameEvictionState::kNotStarted,
            dfh->frame_eviction_state());
  EXPECT_TRUE(dfh->HasPrimarySurface());

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(dfh->HasPrimarySurface());

  // 2. Start a second eviction while hidden and let the empty copy result
  // arrive without an intervening `WasShown()`. `DidCopyStaleContent` must
  // reset `frame_eviction_state_` to `kNotStarted` and complete surface
  // eviction.
  static_cast<viz::FrameEvictorClient*>(dfh)->EvictDelegatedFrame(
      {current_surface_id});
  EXPECT_EQ(DelegatedFrameHost::FrameEvictionState::kPendingEvictionRequests,
            dfh->frame_eviction_state());

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(DelegatedFrameHost::FrameEvictionState::kNotStarted,
            dfh->frame_eviction_state());
  EXPECT_FALSE(dfh->HasPrimarySurface());
}

class DelegatedFrameHostBFCacheTest : public DelegatedFrameHostTest {
 public:
  DelegatedFrameHostBFCacheTest()
      : DelegatedFrameHostTest(
            {::features::kClearSurfaceOnEnterBackForwardCache}) {}

  void SetUp() override {
    DelegatedFrameHostTest::SetUp();
    root_layer_ = std::make_unique<ui::LayerSolidColor>();
    surface_layer_ = std::make_unique<ui::LayerSurface>();
    compositor()->SetRootLayer(root_layer_.get());
    root_layer_->Add(surface_layer_.get());

    EXPECT_CALL(mock_client_, GetDelegatedFrameHostLayer)
        .WillRepeatedly(testing::Return(surface_layer_.get()));
    EXPECT_CALL(mock_client_, DelegatedFrameHostGetGutterColor)
        .WillRepeatedly(testing::Return(SK_ColorWHITE));
    EXPECT_CALL(mock_client_, GetDeviceScaleFactor)
        .WillRepeatedly(testing::Return(1.0f));
    EXPECT_CALL(mock_client_, DelegatedFrameHostIsVisible)
        .WillRepeatedly([this]() { return is_visible_; });
  }

  void TearDown() override {
    if (compositor()) {
      compositor()->SetRootLayer(nullptr);
    }
    surface_layer_.reset();
    root_layer_.reset();
    DelegatedFrameHostTest::TearDown();
  }

 protected:
  base::flat_set<viz::SurfaceRange> GetPendingSurfaceRanges() {
    return compositor()
        ->host_for_testing()
        ->pending_commit_state()
        ->SurfaceRanges();
  }

  void ShowAndNavigate(const viz::LocalSurfaceId& lsid,
                       const gfx::Size& size = gfx::Size(100, 100)) {
    is_visible_ = true;
    delegated_frame_host()->WasShown(lsid, size, std::nullopt);
    delegated_frame_host()->DidNavigate();
  }

  void HideAndEnterBFCache() {
    delegated_frame_host()->DidNavigateMainFramePreCommit();
    is_visible_ = false;
    delegated_frame_host()->WasHidden(DelegatedFrameHost::HiddenCause::kOther);
    delegated_frame_host()->DidEnterBackForwardCache();
  }

  bool is_visible_ = false;
  std::unique_ptr<ui::LayerSolidColor> root_layer_;
  std::unique_ptr<ui::LayerSurface> surface_layer_;
};

TEST_F(DelegatedFrameHostBFCacheTest,
       DidEnterBackForwardCacheClearsPrimarySurfaceAndRestoresFallback) {
  auto* dfh = delegated_frame_host();
  const auto embed_token = base::UnguessableToken::Create();
  const viz::LocalSurfaceId lsid1(1, 1, embed_token);
  const viz::LocalSurfaceId lsid2(2, 1, embed_token);
  const viz::SurfaceId sid1(dfh->frame_sink_id(), lsid1);
  const viz::SurfaceId sid2(dfh->frame_sink_id(), lsid2);

  ShowAndNavigate(lsid1);
  ASSERT_TRUE(dfh->HasPrimarySurface());
  EXPECT_THAT(GetPendingSurfaceRanges(),
              testing::ElementsAre(viz::SurfaceRange(std::nullopt, sid1)));

  HideAndEnterBFCache();
  EXPECT_FALSE(dfh->HasPrimarySurface());
  EXPECT_TRUE(GetPendingSurfaceRanges().empty());
  EXPECT_TRUE(dfh->HasSavedFrame());
  EXPECT_EQ(dfh->GetCurrentSurfaceId(), sid1);
  EXPECT_EQ(dfh->GetBFCacheFallbackSurfaceIdForTesting(), sid1);
  EXPECT_TRUE(dfh->CanCopyFromCompositingSurface());

  // Restoring from BFCache re-embeds the new primary surface with the cached
  // BFCache surface as fallback.
  is_visible_ = true;
  dfh->WasShown(lsid2, gfx::Size(100, 100), std::nullopt);
  EXPECT_TRUE(dfh->HasPrimarySurface());
  ASSERT_TRUE(surface_layer_->GetSurfaceId());
  EXPECT_EQ(*surface_layer_->GetSurfaceId(), sid2);
  EXPECT_EQ(dfh->GetFallbackSurfaceIdForTesting(), sid1);
  EXPECT_THAT(GetPendingSurfaceRanges(),
              testing::ElementsAre(viz::SurfaceRange(sid1, sid2)));
}

TEST_F(DelegatedFrameHostBFCacheTest,
       ResizeWhileInBFCacheDoesNotReEmbedAndClearsFallback) {
  auto* dfh = delegated_frame_host();
  const auto embed_token = base::UnguessableToken::Create();
  const viz::LocalSurfaceId lsid1(1, 1, embed_token);
  const viz::LocalSurfaceId lsid2(2, 1, embed_token);
  const viz::SurfaceId sid2(dfh->frame_sink_id(), lsid2);

  ShowAndNavigate(lsid1, gfx::Size(100, 100));
  HideAndEnterBFCache();
  ASSERT_FALSE(dfh->HasPrimarySurface());
  ASSERT_TRUE(GetPendingSurfaceRanges().empty());

  // Resize while hidden in BFCache: advances oldest_acceptable_fallback and
  // clears bfcache_fallback_, without re-registering any SurfaceRange.
  dfh->EmbedSurface(lsid2, gfx::Size(200, 150),
                    cc::DeadlinePolicy::UseDefaultDeadline());
  EXPECT_FALSE(dfh->HasPrimarySurface());
  EXPECT_TRUE(GetPendingSurfaceRanges().empty());
  EXPECT_FALSE(dfh->GetBFCacheFallbackSurfaceIdForTesting().is_valid());
  EXPECT_EQ(dfh->GetFallbackSurfaceIdForTesting(), sid2);

  // Restoring re-embeds at the new size with fallback at lsid2.
  is_visible_ = true;
  dfh->WasShown(lsid2, gfx::Size(200, 150), std::nullopt);
  EXPECT_TRUE(dfh->HasPrimarySurface());
  ASSERT_TRUE(surface_layer_->GetSurfaceId());
  EXPECT_EQ(*surface_layer_->GetSurfaceId(), sid2);
  EXPECT_EQ(dfh->GetFallbackSurfaceIdForTesting(), sid2);
  EXPECT_THAT(GetPendingSurfaceRanges(),
              testing::ElementsAre(viz::SurfaceRange(sid2, sid2)));
}

TEST_F(DelegatedFrameHostBFCacheTest,
       EvictWhileInBFCacheSkipsStaleContentCopyAndEvictsInViz) {
  auto* dfh = delegated_frame_host();
  const auto embed_token = base::UnguessableToken::Create();
  const viz::LocalSurfaceId lsid1(1, 1, embed_token);
  const viz::SurfaceId sid1(dfh->frame_sink_id(), lsid1);

  ShowAndNavigate(lsid1);
  HideAndEnterBFCache();
  ASSERT_FALSE(dfh->HasPrimarySurface());
  ASSERT_TRUE(dfh->HasSavedFrame());

  // Even when ShouldShowStaleContentOnEviction returns true (CrOS), eviction
  // skips the stale-content copy because HasPrimarySurface() is false.
  EXPECT_CALL(mock_client_, ShouldShowStaleContentOnEviction)
      .WillOnce(testing::Return(true));
  EXPECT_CALL(mock_client_, InvalidateLocalSurfaceIdOnEviction).Times(1);

  static_cast<viz::FrameEvictorClient*>(dfh)->EvictDelegatedFrame({sid1});
  EXPECT_EQ(DelegatedFrameHost::FrameEvictionState::kNotStarted,
            dfh->frame_eviction_state());
  EXPECT_EQ(std::nullopt, image_transport_factory_->frame_sink_manager()
                              .TakeLastRequestSurfaceId());
  EXPECT_THAT(image_transport_factory_->frame_sink_manager()
                  .TakeLastEvictedSurfaceIds(),
              testing::ElementsAre(sid1));
  EXPECT_FALSE(dfh->HasSavedFrame());
}

TEST_F(DelegatedFrameHostBFCacheTest,
       DidEnterBackForwardCacheAfterPreCommitEmbedClearsPrimarySurface) {
  auto* dfh = delegated_frame_host();
  const auto embed_token = base::UnguessableToken::Create();
  const viz::LocalSurfaceId lsid1(1, 1, embed_token);
  const viz::LocalSurfaceId lsid2(2, 1, embed_token);
  const viz::LocalSurfaceId lsid3(3, 1, embed_token);
  const viz::SurfaceId sid1(dfh->frame_sink_id(), lsid1);
  const viz::SurfaceId sid2(dfh->frame_sink_id(), lsid2);
  const viz::SurfaceId sid3(dfh->frame_sink_id(), lsid3);

  ShowAndNavigate(lsid1);
  dfh->ResetFallbackToFirstNavigationSurface();
  ASSERT_EQ(dfh->GetFallbackSurfaceIdForTesting(), sid1);

  // Simulate an EmbedSurface() arriving between DidNavigateMainFramePreCommit()
  // and DidEnterBackForwardCache() (e.g., Hi-DPI capture or resize).
  dfh->DidNavigateMainFramePreCommit();
  dfh->EmbedSurface(lsid2, gfx::Size(100, 100),
                    cc::DeadlinePolicy::UseDefaultDeadline());
  is_visible_ = false;
  dfh->WasHidden(DelegatedFrameHost::HiddenCause::kOther);
  dfh->DidEnterBackForwardCache();

  EXPECT_FALSE(dfh->HasPrimarySurface());
  EXPECT_TRUE(GetPendingSurfaceRanges().empty());
  EXPECT_EQ(dfh->GetCurrentSurfaceId(), sid2);
  EXPECT_FALSE(dfh->GetBFCacheFallbackSurfaceIdForTesting().is_valid());
  EXPECT_EQ(dfh->GetFallbackSurfaceIdForTesting(), sid1);

  // Restoring re-embeds the new primary surface while preserving fallback.
  is_visible_ = true;
  dfh->WasShown(lsid3, gfx::Size(100, 100), std::nullopt);
  EXPECT_TRUE(dfh->HasPrimarySurface());
  ASSERT_TRUE(surface_layer_->GetSurfaceId());
  EXPECT_EQ(*surface_layer_->GetSurfaceId(), sid3);
  EXPECT_EQ(dfh->GetFallbackSurfaceIdForTesting(), sid1);
  EXPECT_THAT(GetPendingSurfaceRanges(),
              testing::ElementsAre(viz::SurfaceRange(sid1, sid3)));
}

}  // namespace content
