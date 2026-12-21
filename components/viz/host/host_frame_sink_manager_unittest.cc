// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/host/host_frame_sink_manager.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "components/viz/common/display/renderer_settings.h"
#include "components/viz/common/surfaces/frame_sink_id.h"
#include "components/viz/common/surfaces/surface_id.h"
#include "components/viz/common/surfaces/surface_info.h"
#include "components/viz/test/compositor_frame_helpers.h"
#include "components/viz/test/fake_host_frame_sink_client.h"
#include "components/viz/test/fake_surface_observer.h"
#include "components/viz/test/mock_compositor_frame_sink_client.h"
#include "components/viz/test/mock_display_client.h"
#include "components/viz/test/test_frame_sink_manager.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/viz/privileged/mojom/compositing/frame_sink_manager.mojom.h"
#include "services/viz/public/mojom/compositing/compositor_frame_sink.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;

namespace viz {
namespace {

constexpr FrameSinkId kFrameSinkParent1(1, 1);
constexpr FrameSinkId kFrameSinkParent2(2, 1);
constexpr FrameSinkId kFrameSinkChild1(3, 1);
constexpr FrameSinkId kFrameSinkChild2(4, 1);

// Holds the four interface objects needed to create a RootCompositorFrameSink.
struct RootCompositorFrameSinkData {
  mojom::RootCompositorFrameSinkParamsPtr BuildParams(
      const FrameSinkId& frame_sink_id) {
    auto params = mojom::RootCompositorFrameSinkParams::New();
    params->gpu_compositing = false;
    params->frame_sink_id = frame_sink_id;
    params->widget = gpu::kNullSurfaceHandle;
    params->compositor_frame_sink =
        compositor_frame_sink.BindNewEndpointAndPassReceiver();
    params->compositor_frame_sink_client =
        compositor_frame_sink_client.BindInterfaceRemote();
    params->display_private = display_private.BindNewEndpointAndPassReceiver();
    params->display_client = display_client.BindRemote();
    return params;
  }

  mojo::AssociatedRemote<mojom::CompositorFrameSink> compositor_frame_sink;
  MockCompositorFrameSinkClient compositor_frame_sink_client;
  mojo::AssociatedRemote<mojom::DisplayPrivate> display_private;
  MockDisplayClient display_client;
};

// A mock implementation of mojom::FrameSinkManager.
class MockFrameSinkManagerImpl : public TestFrameSinkManagerImpl {
 public:
  MockFrameSinkManagerImpl() = default;
  ~MockFrameSinkManagerImpl() override = default;

  // mojom::FrameSinkManager:
  MOCK_METHOD3(
      RegisterFrameSinkId,
      void(const FrameSinkId& frame_sink_id,
           bool report_activation,
           const std::optional<FrameSinkId>& unbounded_owner_frame_sink_id));
  void InvalidateFrameSinkId(const FrameSinkId& frame_sink_id,
                             InvalidateFrameSinkIdCallback callback) override {
    MockInvalidateFrameSinkId(frame_sink_id);
    if (run_invalidate_frame_sink_callback_) {
      std::move(callback).Run();
    } else {
      CHECK(!invalidate_callback_);
      invalidate_callback_ = std::move(callback);
    }
  }
  MOCK_METHOD1(MockInvalidateFrameSinkId,
               void(const FrameSinkId& frame_sink_id));
  MOCK_METHOD1(RequestNonEmptyFrameNotification,
               void(const FrameSinkId& frame_sink_id));
  MOCK_METHOD1(CancelNonEmptyFrameNotification,
               void(const FrameSinkId& frame_sink_id));
  MOCK_METHOD2(SetFrameSinkDebugLabel,
               void(const FrameSinkId& frame_sink_id,
                    const std::string& debug_label));
  MOCK_METHOD2(SetUndrawnFrameThrottleDisabled,
               void(const FrameSinkId& frame_sink_id, bool disabled));
  MOCK_METHOD5(CreateCompositorFrameSink,
               void(const FrameSinkId&,
                    const std::optional<FrameSinkBundleId>&,
                    mojo::PendingReceiver<mojom::CompositorFrameSink>,
                    mojo::PendingRemote<mojom::CompositorFrameSinkClient>,
                    input::mojom::RenderInputRouterConfigPtr));
  void CreateRootCompositorFrameSink(
      mojom::RootCompositorFrameSinkParamsPtr params) override {
    MockCreateRootCompositorFrameSink(params->frame_sink_id);
  }
  MOCK_METHOD1(MockCreateRootCompositorFrameSink,
               void(const FrameSinkId& frame_sink_id));
  void DestroyCompositorFrameSink(
      const FrameSinkId& frame_sink_id,
      DestroyCompositorFrameSinkCallback callback) override {
    MockDestroyCompositorFrameSink(frame_sink_id);
    std::move(callback).Run();
  }
  MOCK_METHOD1(MockDestroyCompositorFrameSink,
               void(const FrameSinkId& frame_sink_id));
  MOCK_METHOD2(RegisterFrameSinkHierarchy,
               void(const FrameSinkId& parent, const FrameSinkId& child));
  MOCK_METHOD2(UnregisterFrameSinkHierarchy,
               void(const FrameSinkId& parent, const FrameSinkId& child));
  MOCK_METHOD(void,
              Throttle,
              (const std::vector<FrameSinkId>& ids, base::TimeDelta interval),
              (override));
  MOCK_METHOD(void,
              StartThrottlingAllFrameSinks,
              (base::TimeDelta interval),
              (override));

  void set_run_invalidate_frame_sink_callback(bool run) {
    run_invalidate_frame_sink_callback_ = run;
  }

  void RunInvalidateFrameSinkCallback() {
    EXPECT_TRUE(invalidate_callback_);
    std::move(invalidate_callback_).Run();
  }

 private:
  bool run_invalidate_frame_sink_callback_ = true;
  InvalidateFrameSinkIdCallback invalidate_callback_;
};

}  // namespace

class HostFrameSinkManagerTest : public testing::Test {
 public:
  HostFrameSinkManagerTest() { ConnectToGpu(); }

  HostFrameSinkManagerTest(const HostFrameSinkManagerTest&) = delete;
  HostFrameSinkManagerTest& operator=(const HostFrameSinkManagerTest&) = delete;

  ~HostFrameSinkManagerTest() override = default;

  HostFrameSinkManager& host() { return host_manager_; }
  MockFrameSinkManagerImpl& impl() { return *manager_impl_; }

  mojom::FrameSinkManagerClient* GetFrameSinkManagerClient() {
    return static_cast<mojom::FrameSinkManagerClient*>(&host_manager_);
  }

  bool FrameSinkDataExists(const FrameSinkId& frame_sink_id) const {
    return host_manager_.frame_sink_data_map_.count(frame_sink_id) > 0;
  }

  bool IsBoundToFrameSinkManager() {
    return host_manager_.frame_sink_manager_remote_.is_bound() ||
           host_manager_.frame_sink_manager_client_receiver_.is_bound();
  }

  bool DisplayHitTestQueryExists(const FrameSinkId& frame_sink_id) {
    return host_manager_.display_hit_test_query_.count(frame_sink_id) > 0;
  }

  void RegisterFrameSinkIdWithFakeClient(
      const FrameSinkId& frame_sink_id,
      ReportFirstSurfaceActivation report_activation) {
    host_manager_.RegisterFrameSinkId(frame_sink_id, &host_client_,
                                      report_activation);
  }

  void FlushHostAndVerifyExpectations() {
    host_manager_.frame_sink_manager_remote_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&impl());
  }

  // RequestNonEmptyFrameNotification() requires a registered FrameSinkId.
  void RegisterFrameSinkIdForNonEmptyFrame(const FrameSinkId& frame_sink_id) {
    EXPECT_CALL(impl(), RegisterFrameSinkId(frame_sink_id,
                                            false /* report_activation */, _));
    RegisterFrameSinkIdWithFakeClient(frame_sink_id,
                                      ReportFirstSurfaceActivation::kNo);
    FlushHostAndVerifyExpectations();
  }

  // Destroys FrameSinkManagerImpl which kills the message pipes.
  void KillGpu() { manager_impl_.reset(); }

  // Connects HostFrameSinkManager to FrameSinkManagerImpl using Mojo.
  void ConnectToGpu() {
    DCHECK(!manager_impl_);

    manager_impl_ =
        std::make_unique<testing::StrictMock<MockFrameSinkManagerImpl>>();

    mojo::PendingRemote<mojom::FrameSinkManager> frame_sink_manager;
    mojo::PendingReceiver<mojom::FrameSinkManager> frame_sink_manager_receiver =
        frame_sink_manager.InitWithNewPipeAndPassReceiver();
    mojo::PendingRemote<mojom::FrameSinkManagerClient>
        frame_sink_manager_client;
    mojo::PendingReceiver<mojom::FrameSinkManagerClient>
        frame_sink_manager_client_receiver =
            frame_sink_manager_client.InitWithNewPipeAndPassReceiver();

    host_manager_.BindAndSetManager(
        std::move(frame_sink_manager_client_receiver), nullptr,
        std::move(frame_sink_manager));
    manager_impl_->BindReceiver(std::move(frame_sink_manager_receiver),
                                std::move(frame_sink_manager_client));
  }

 protected:
  FakeHostFrameSinkClient host_client_;  // Must outlive `host_manager_`
  HostFrameSinkManager host_manager_;
  // We use a StrictMock because tests rely on it to ensure no unexpected API
  // calls are made.
  std::unique_ptr<testing::StrictMock<MockFrameSinkManagerImpl>> manager_impl_;
};

// Verify that registering and destroying multiple CompositorFrameSinks works
// correctly when one of the CompositorFrameSinks hasn't been created.
TEST_F(HostFrameSinkManagerTest, CreateCompositorFrameSinks) {
  // Register then create CompositorFrameSink for child.
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);
  EXPECT_TRUE(FrameSinkDataExists(kFrameSinkChild1));

  MockCompositorFrameSinkClient compositor_frame_sink_client;
  mojo::Remote<mojom::CompositorFrameSink> compositor_frame_sink;
  EXPECT_CALL(impl(), CreateCompositorFrameSink(kFrameSinkChild1, _, _, _, _));
  host().CreateCompositorFrameSink(
      kFrameSinkChild1, compositor_frame_sink.BindNewPipeAndPassReceiver(),
      compositor_frame_sink_client.BindInterfaceRemote());
  FlushHostAndVerifyExpectations();

  // Register but don't actually create CompositorFrameSink for parent.
  RegisterFrameSinkIdWithFakeClient(kFrameSinkParent1,
                                    ReportFirstSurfaceActivation::kYes);
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1,
                                          true /* report_activation */, _));

  // Register should call through to FrameSinkManagerImpl and should work even
  // though |kFrameSinkParent1| was not created yet.
  EXPECT_CALL(impl(),
              RegisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1));
  host().RegisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1);

  // Destroy the CompositorFrameSink.
  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkChild1));
  host().InvalidateFrameSinkId(kFrameSinkChild1, &host_client_, {});
  FlushHostAndVerifyExpectations();

  // Unregister should work after the CompositorFrameSink is destroyed.
  EXPECT_CALL(impl(), UnregisterFrameSinkHierarchy(kFrameSinkParent1,
                                                   kFrameSinkChild1));
  host().UnregisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1);
  FlushHostAndVerifyExpectations();

  // Data for |kFrameSinkChild1| should be deleted now.
  EXPECT_FALSE(FrameSinkDataExists(kFrameSinkChild1));
}

// Verify that that creating two RootCompositorFrameSinks works.
TEST_F(HostFrameSinkManagerTest, CreateRootCompositorFrameSinks) {
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);
  RootCompositorFrameSinkData root_data1;

  EXPECT_CALL(impl(), MockCreateRootCompositorFrameSink(kFrameSinkChild1));
  host().CreateRootCompositorFrameSink(
      root_data1.BuildParams(kFrameSinkChild1));
  EXPECT_TRUE(FrameSinkDataExists(kFrameSinkChild1));

  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkParent1,
                                    ReportFirstSurfaceActivation::kYes);
  RootCompositorFrameSinkData root_data2;
  EXPECT_CALL(impl(), MockCreateRootCompositorFrameSink(kFrameSinkParent1));
  host().CreateRootCompositorFrameSink(
      root_data2.BuildParams(kFrameSinkParent1));
  EXPECT_TRUE(FrameSinkDataExists(kFrameSinkParent1));

  // Verify that registering and unregistering frame sink hierarchy works.
  EXPECT_CALL(impl(),
              RegisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1));
  host().RegisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1);

  EXPECT_CALL(impl(), UnregisterFrameSinkHierarchy(kFrameSinkParent1,
                                                   kFrameSinkChild1));
  host().UnregisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1);
  FlushHostAndVerifyExpectations();

  // We should still have the CompositorFrameSink data for |kFrameSinkChild1|.
  EXPECT_TRUE(FrameSinkDataExists(kFrameSinkChild1));

  // Data for |kFrameSinkChild1| should be deleted when everything is destroyed.
  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkChild1));
  host().InvalidateFrameSinkId(kFrameSinkChild1, &host_client_, {});
  EXPECT_FALSE(FrameSinkDataExists(kFrameSinkChild1));

  // Data for |kFrameSinkParent1| should be deleted when everything is
  // destroyed.
  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkParent1));
  host().InvalidateFrameSinkId(kFrameSinkParent1, &host_client_, {});
  EXPECT_FALSE(FrameSinkDataExists(kFrameSinkParent1));
  FlushHostAndVerifyExpectations();
}

// Verify that multiple parents in the frame sink hierarchy works.
TEST_F(HostFrameSinkManagerTest, HierarchyMultipleParents) {
  // Register two parent and child CompositorFrameSink.
  const FrameSinkId& id_parent1 = kFrameSinkParent1;
  EXPECT_CALL(impl(),
              RegisterFrameSinkId(id_parent1, true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(id_parent1,
                                    ReportFirstSurfaceActivation::kYes);
  RootCompositorFrameSinkData root_data1;
  EXPECT_CALL(impl(), MockCreateRootCompositorFrameSink(id_parent1));
  host().CreateRootCompositorFrameSink(root_data1.BuildParams(id_parent1));

  const FrameSinkId& id_parent2 = kFrameSinkChild1;
  EXPECT_CALL(impl(),
              RegisterFrameSinkId(id_parent2, true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(id_parent2,
                                    ReportFirstSurfaceActivation::kYes);
  RootCompositorFrameSinkData root_data2;
  EXPECT_CALL(impl(), MockCreateRootCompositorFrameSink(id_parent2));
  host().CreateRootCompositorFrameSink(root_data2.BuildParams(id_parent2));

  const FrameSinkId& id_child = kFrameSinkParent2;
  EXPECT_CALL(impl(),
              RegisterFrameSinkId(id_child, true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(id_child,
                                    ReportFirstSurfaceActivation::kYes);
  MockCompositorFrameSinkClient compositor_frame_sink_client;
  mojo::Remote<mojom::CompositorFrameSink> compositor_frame_sink;
  EXPECT_CALL(impl(), CreateCompositorFrameSink(id_child, _, _, _, _));
  host().CreateCompositorFrameSink(
      id_child, compositor_frame_sink.BindNewPipeAndPassReceiver(),
      compositor_frame_sink_client.BindInterfaceRemote());

  // Register |id_parent1| in hierarchy first, this is the original window
  // embedding.
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_parent1, id_child));
  host().RegisterFrameSinkHierarchy(id_parent1, id_child);

  // Register |id_parent2| in hierarchy second, this is a second embedding for
  // something like alt-tab on a different monitor.
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_parent2, id_child));
  host().RegisterFrameSinkHierarchy(id_parent2, id_child);
  FlushHostAndVerifyExpectations();

  // Unregistering hierarchy with multiple parents should also work.
  EXPECT_CALL(impl(), UnregisterFrameSinkHierarchy(id_parent2, id_child));
  host().UnregisterFrameSinkHierarchy(id_parent2, id_child);

  EXPECT_CALL(impl(), UnregisterFrameSinkHierarchy(id_parent1, id_child));
  host().UnregisterFrameSinkHierarchy(id_parent1, id_child);
  FlushHostAndVerifyExpectations();
}

// Requests to disable the undrawn frame throttle are counted per frame sink,
// and only the first and the last reach viz.
TEST_F(HostFrameSinkManagerTest, DisableUndrawnFrameThrottleIsCounted) {
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);

  EXPECT_CALL(impl(), SetUndrawnFrameThrottleDisabled(kFrameSinkChild1, true));
  base::ScopedClosureRunner first =
      host().DisableUndrawnFrameThrottle(kFrameSinkChild1);
  base::ScopedClosureRunner second =
      host().DisableUndrawnFrameThrottle(kFrameSinkChild1);
  FlushHostAndVerifyExpectations();

  // Still disabled while one request is left.
  first.RunAndReset();
  FlushHostAndVerifyExpectations();

  EXPECT_CALL(impl(), SetUndrawnFrameThrottleDisabled(kFrameSinkChild1, false));
  second.RunAndReset();
  FlushHostAndVerifyExpectations();
}

// A request can outlive its frame sink, e.g. when a widget is destroyed before
// the request holder notices. Viz drops the request when the frame sink is
// invalidated, so releasing it afterwards sends nothing and only cleans up the
// data of the frame sink.
TEST_F(HostFrameSinkManagerTest, DisableUndrawnFrameThrottleOutlivesFrameSink) {
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);

  EXPECT_CALL(impl(), SetUndrawnFrameThrottleDisabled(kFrameSinkChild1, true));
  base::ScopedClosureRunner request =
      host().DisableUndrawnFrameThrottle(kFrameSinkChild1);
  FlushHostAndVerifyExpectations();

  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkChild1));
  host().InvalidateFrameSinkId(kFrameSinkChild1, &host_client_, {});
  FlushHostAndVerifyExpectations();

  // The data stays while a request refers to it.
  EXPECT_TRUE(FrameSinkDataExists(kFrameSinkChild1));

  request.RunAndReset();
  FlushHostAndVerifyExpectations();
  EXPECT_FALSE(FrameSinkDataExists(kFrameSinkChild1));
}

// A request made before the frame sink is registered is only sent with the
// registration, since viz ignores requests for unknown frame sinks.
TEST_F(HostFrameSinkManagerTest,
       DisableUndrawnFrameThrottleSentOnRegistration) {
  base::ScopedClosureRunner request =
      host().DisableUndrawnFrameThrottle(kFrameSinkChild1);
  FlushHostAndVerifyExpectations();

  {
    testing::InSequence sequence;
    EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                            true /* report_activation */, _));
    EXPECT_CALL(impl(),
                SetUndrawnFrameThrottleDisabled(kFrameSinkChild1, true));
  }
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);
  FlushHostAndVerifyExpectations();
}

TEST_F(HostFrameSinkManagerTest,
       DisableUndrawnFrameThrottleSurvivesGpuRestart) {
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);
  EXPECT_CALL(impl(), SetUndrawnFrameThrottleDisabled(kFrameSinkChild1, true));
  base::ScopedClosureRunner request =
      host().DisableUndrawnFrameThrottle(kFrameSinkChild1);
  FlushHostAndVerifyExpectations();

  KillGpu();
  {
    base::RunLoop connection_lost_run_loop;
    host().SetConnectionLostCallback(connection_lost_run_loop.QuitClosure());
    connection_lost_run_loop.Run();
  }

  ConnectToGpu();
  {
    testing::InSequence sequence;
    EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                            true /* report_activation */, _));
    EXPECT_CALL(impl(),
                SetUndrawnFrameThrottleDisabled(kFrameSinkChild1, true));
  }
  FlushHostAndVerifyExpectations();
}

// Verify that a frame sink can't be registered as its own parent.
TEST_F(HostFrameSinkManagerTest, HierarchyRejectsSelfEdge) {
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkParent1,
                                    ReportFirstSurfaceActivation::kYes);

  // The StrictMock fails the test if the edge is sent to Viz.
  EXPECT_FALSE(
      host().RegisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkParent1));
  FlushHostAndVerifyExpectations();
}

// Verify that edges which would close a cycle in the hierarchy are rejected.
TEST_F(HostFrameSinkManagerTest, HierarchyRejectsCycle) {
  const FrameSinkId& id_root = kFrameSinkParent1;
  const FrameSinkId& id_middle = kFrameSinkParent2;
  const FrameSinkId& id_leaf = kFrameSinkChild1;
  for (const FrameSinkId& frame_sink_id : {id_root, id_middle, id_leaf}) {
    EXPECT_CALL(impl(), RegisterFrameSinkId(frame_sink_id,
                                            true /* report_activation */, _));
    RegisterFrameSinkIdWithFakeClient(frame_sink_id,
                                      ReportFirstSurfaceActivation::kYes);
  }

  // Build the chain root -> middle -> leaf.
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_root, id_middle));
  EXPECT_TRUE(host().RegisterFrameSinkHierarchy(id_root, id_middle));
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_middle, id_leaf));
  EXPECT_TRUE(host().RegisterFrameSinkHierarchy(id_middle, id_leaf));
  FlushHostAndVerifyExpectations();

  // Each of these would close a cycle, so none are sent to Viz. The StrictMock
  // fails the test if one is.
  EXPECT_FALSE(host().RegisterFrameSinkHierarchy(id_middle, id_root));
  EXPECT_FALSE(host().RegisterFrameSinkHierarchy(id_leaf, id_middle));
  EXPECT_FALSE(host().RegisterFrameSinkHierarchy(id_leaf, id_root));
  FlushHostAndVerifyExpectations();

  // Once middle -> leaf is gone, leaf -> root no longer closes a cycle.
  EXPECT_CALL(impl(), UnregisterFrameSinkHierarchy(id_middle, id_leaf));
  host().UnregisterFrameSinkHierarchy(id_middle, id_leaf);
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_leaf, id_root));
  EXPECT_TRUE(host().RegisterFrameSinkHierarchy(id_leaf, id_root));
  FlushHostAndVerifyExpectations();
}

// Verify that a frame sink can have two parents that share an ancestor (a
// diamond), and that a cycle through the diamond is still rejected.
TEST_F(HostFrameSinkManagerTest, HierarchyAllowsDiamond) {
  const FrameSinkId& id_top = kFrameSinkParent1;
  const FrameSinkId& id_left = kFrameSinkParent2;
  const FrameSinkId& id_right = kFrameSinkChild1;
  const FrameSinkId& id_bottom = kFrameSinkChild2;
  for (const FrameSinkId& frame_sink_id :
       {id_top, id_left, id_right, id_bottom}) {
    EXPECT_CALL(impl(), RegisterFrameSinkId(frame_sink_id,
                                            true /* report_activation */, _));
    RegisterFrameSinkIdWithFakeClient(frame_sink_id,
                                      ReportFirstSurfaceActivation::kYes);
  }

  // Build top -> {left, right} -> bottom. The last edge gives bottom a second
  // parent without creating a cycle, so it's allowed.
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_top, id_left));
  EXPECT_TRUE(host().RegisterFrameSinkHierarchy(id_top, id_left));
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_top, id_right));
  EXPECT_TRUE(host().RegisterFrameSinkHierarchy(id_top, id_right));
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_left, id_bottom));
  EXPECT_TRUE(host().RegisterFrameSinkHierarchy(id_left, id_bottom));
  EXPECT_CALL(impl(), RegisterFrameSinkHierarchy(id_right, id_bottom));
  EXPECT_TRUE(host().RegisterFrameSinkHierarchy(id_right, id_bottom));
  FlushHostAndVerifyExpectations();

  // bottom -> top would close a cycle through both sides of the diamond.
  EXPECT_FALSE(host().RegisterFrameSinkHierarchy(id_bottom, id_top));
  FlushHostAndVerifyExpectations();
}

// Verify that HostFrameSinkManager can handle restarting after a GPU crash.
TEST_F(HostFrameSinkManagerTest, RestartOnGpuCrash) {
  // Register two FrameSinkIds, hierarchy between them and create a
  // CompositorFrameSink for one.
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkParent1,
                                    ReportFirstSurfaceActivation::kYes);
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);
  EXPECT_CALL(impl(),
              RegisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1));
  host().RegisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1);

  RootCompositorFrameSinkData root_data;
  EXPECT_CALL(impl(), MockCreateRootCompositorFrameSink(kFrameSinkParent1));
  host().CreateRootCompositorFrameSink(
      root_data.BuildParams(kFrameSinkParent1));

  MockCompositorFrameSinkClient compositor_frame_sink_client;
  mojo::Remote<mojom::CompositorFrameSink> compositor_frame_sink;
  EXPECT_CALL(impl(), CreateCompositorFrameSink(kFrameSinkChild1, _, _, _, _));
  host().CreateCompositorFrameSink(
      kFrameSinkChild1, compositor_frame_sink.BindNewPipeAndPassReceiver(),
      compositor_frame_sink_client.BindInterfaceRemote());

  EXPECT_TRUE(IsBoundToFrameSinkManager());

  // Verify registration and CompositorFrameSink creation happened.
  FlushHostAndVerifyExpectations();

  // Kill the GPU. HostFrameSinkManager will have a connection error on the
  // message pipe and should clear state appropriately.
  KillGpu();
  {
    base::RunLoop run_loop;
    host().SetConnectionLostCallback(run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_FALSE(IsBoundToFrameSinkManager());

  // Verify that when HostFrameSinkManager is connected to the GPU again it
  // reregisters FrameSinkIds and FrameSink hierarchy.
  ConnectToGpu();
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1,
                                          true /* report_activation */, _));
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  EXPECT_CALL(impl(),
              RegisterFrameSinkHierarchy(kFrameSinkParent1, kFrameSinkChild1));
  FlushHostAndVerifyExpectations();

  EXPECT_TRUE(IsBoundToFrameSinkManager());
}

// Verifies that HostFrameSinkManager sends the unbounded owner of a FrameSinkId
// to Viz when it registers it, including when it registers it again after a GPU
// crash.
TEST_F(HostFrameSinkManagerTest, RegisterFrameSinkIdWithUnboundedOwner) {
  // `kFrameSinkChild1` is an unbounded surface's FrameSinkId, owned by
  // `kFrameSinkParent1`. `kFrameSinkChild2` has no owner.
  EXPECT_CALL(impl(), RegisterFrameSinkId(
                          kFrameSinkChild1, false /* report_activation */,
                          std::optional<FrameSinkId>(kFrameSinkParent1)));
  host().RegisterFrameSinkId(kFrameSinkChild1, &host_client_,
                             ReportFirstSurfaceActivation::kNo,
                             kFrameSinkParent1);
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild2,
                                          false /* report_activation */,
                                          std::optional<FrameSinkId>()));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild2,
                                    ReportFirstSurfaceActivation::kNo);
  FlushHostAndVerifyExpectations();

  KillGpu();
  {
    base::RunLoop run_loop;
    host().SetConnectionLostCallback(run_loop.QuitClosure());
    run_loop.Run();
  }
  ConnectToGpu();
  EXPECT_CALL(impl(), RegisterFrameSinkId(
                          kFrameSinkChild1, false /* report_activation */,
                          std::optional<FrameSinkId>(kFrameSinkParent1)));
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild2,
                                          false /* report_activation */,
                                          std::optional<FrameSinkId>()));
  FlushHostAndVerifyExpectations();

  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkChild1));
  host().InvalidateFrameSinkId(kFrameSinkChild1, &host_client_, {});
  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkChild2));
  host().InvalidateFrameSinkId(kFrameSinkChild2, &host_client_, {});
  FlushHostAndVerifyExpectations();
}

// Verify that HostFrameSinkManager does early return when trying to send
// hit-test data after HitTestQuery was deleted.
TEST_F(HostFrameSinkManagerTest, DeletedHitTestQuery) {
  // Register a FrameSinkId, and create a RootCompositorFrameSink, which should
  // create a HitTestQuery.
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkParent1,
                                    ReportFirstSurfaceActivation::kYes);
  RootCompositorFrameSinkData root_data;
  EXPECT_CALL(impl(), MockCreateRootCompositorFrameSink(kFrameSinkParent1));
  host().CreateRootCompositorFrameSink(
      root_data.BuildParams(kFrameSinkParent1));

  EXPECT_TRUE(DisplayHitTestQueryExists(kFrameSinkParent1));

  // Verify RootCompositorFrameSink was created on other end of message pipe.
  FlushHostAndVerifyExpectations();

  GetFrameSinkManagerClient()->OnAggregatedHitTestRegionListUpdated(
      kFrameSinkParent1, {});
  // Continue to send hit-test data to HitTestQuery associated with
  // kFrameSinkChild1.

  host().InvalidateFrameSinkId(kFrameSinkParent1, &host_client_, {});
  // Invalidating kFrameSinkChild1 would delete the corresponding HitTestQuery,
  // so further msgs to that HitTestQuery should be dropped.
  EXPECT_FALSE(DisplayHitTestQueryExists(kFrameSinkParent1));
  GetFrameSinkManagerClient()->OnAggregatedHitTestRegionListUpdated(
      kFrameSinkParent1, {});
}

// Verify that on lost context a RootCompositorFrameSink can be recreated.
TEST_F(HostFrameSinkManagerTest, ContextLossRecreateRoot) {
  // Register a FrameSinkId, and create a RootCompositorFrameSink.
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkParent1,
                                    ReportFirstSurfaceActivation::kYes);
  RootCompositorFrameSinkData root_data1;
  host().CreateRootCompositorFrameSink(
      root_data1.BuildParams(kFrameSinkParent1));

  // Verify RootCompositorFrameSink was created on other end of message pipe.
  EXPECT_CALL(impl(), MockCreateRootCompositorFrameSink(kFrameSinkParent1));
  FlushHostAndVerifyExpectations();

  // Create a new RootCompositorFrameSink and try to connect it with the same
  // FrameSinkId. This will happen if the browser GL context is lost.
  RootCompositorFrameSinkData root_data2;
  host().CreateRootCompositorFrameSink(
      root_data2.BuildParams(kFrameSinkParent1));

  // Verify RootCompositorFrameSink is destroyed and then recreated.
  EXPECT_CALL(impl(), MockDestroyCompositorFrameSink(kFrameSinkParent1));
  EXPECT_CALL(impl(), MockCreateRootCompositorFrameSink(kFrameSinkParent1));
  FlushHostAndVerifyExpectations();
}

// Verify that on lost context a CompositorFrameSink can be recreated.
TEST_F(HostFrameSinkManagerTest, ContextLossRecreateNonRoot) {
  // Register a FrameSinkId and create a CompositorFrameSink.
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);
  MockCompositorFrameSinkClient compositor_frame_sink_client1;
  mojo::Remote<mojom::CompositorFrameSink> compositor_frame_sink1;
  host().CreateCompositorFrameSink(
      kFrameSinkChild1, compositor_frame_sink1.BindNewPipeAndPassReceiver(),
      compositor_frame_sink_client1.BindInterfaceRemote());

  // Verify CompositorFrameSink was created on other end of message pipe.
  EXPECT_CALL(impl(), CreateCompositorFrameSink(kFrameSinkChild1, _, _, _, _));
  FlushHostAndVerifyExpectations();

  // Create a new CompositorFrameSink and try to connect it with the same
  // FrameSinkId. This will happen if the client GL context is lost.
  MockCompositorFrameSinkClient compositor_frame_sink_client2;
  mojo::Remote<mojom::CompositorFrameSink> compositor_frame_sink2;
  host().CreateCompositorFrameSink(
      kFrameSinkChild1, compositor_frame_sink2.BindNewPipeAndPassReceiver(),
      compositor_frame_sink_client2.BindInterfaceRemote());

  // Verify CompositorFrameSink is destroyed and then recreated.
  EXPECT_CALL(impl(), MockDestroyCompositorFrameSink(kFrameSinkChild1));
  EXPECT_CALL(impl(), CreateCompositorFrameSink(kFrameSinkChild1, _, _, _, _));
  FlushHostAndVerifyExpectations();
}

TEST_F(HostFrameSinkManagerTest, InvalidateFrameSinkIdCallback) {
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1, true, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkParent1,
                                    ReportFirstSurfaceActivation::kYes);
  FlushHostAndVerifyExpectations();

  bool callback_called = false;
  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkParent1));

  host().InvalidateFrameSinkId(
      kFrameSinkParent1, &host_client_,
      base::BindLambdaForTesting([&]() { callback_called = true; }));
  FlushHostAndVerifyExpectations();
  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(FrameSinkDataExists(kFrameSinkParent1));
}

TEST_F(HostFrameSinkManagerTest,
       InvalidateFrameSinkIdCallbackOnConnectionError) {
  bool callback_called = false;
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkParent1, true, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkParent1,
                                    ReportFirstSurfaceActivation::kYes);
  MockCompositorFrameSinkClient compositor_frame_sink_client;
  mojo::Remote<mojom::CompositorFrameSink> compositor_frame_sink;
  EXPECT_CALL(impl(), CreateCompositorFrameSink(kFrameSinkParent1, _, _, _, _));
  host().CreateCompositorFrameSink(
      kFrameSinkParent1, compositor_frame_sink.BindNewPipeAndPassReceiver(),
      compositor_frame_sink_client.BindInterfaceRemote());
  FlushHostAndVerifyExpectations();

  // Now invalidate, but skip running the callback.
  impl().set_run_invalidate_frame_sink_callback(false);
  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkParent1));
  host().InvalidateFrameSinkId(
      kFrameSinkParent1, &host_client_,
      base::BindLambdaForTesting([&]() { callback_called = true; }));
  FlushHostAndVerifyExpectations();
  EXPECT_FALSE(FrameSinkDataExists(kFrameSinkParent1));
  EXPECT_FALSE(callback_called);

  // Simulate disconnect by directly calling the disconnect handler.
  host().OnConnectionLost();
  EXPECT_TRUE(callback_called);

  // Mojo expects its callback to be run and not dropped.
  impl().RunInvalidateFrameSinkCallback();
}

TEST_F(HostFrameSinkManagerTest, ThrottleFramePainting) {
  const std::vector<FrameSinkId> frame_sink_ids{
      FrameSinkId(1, 1), FrameSinkId(2, 2), FrameSinkId(3, 3)};
  constexpr base::TimeDelta interval = base::Hertz(10);
  EXPECT_CALL(impl(), Throttle(frame_sink_ids, interval));
  host().Throttle(frame_sink_ids, interval);

  FlushHostAndVerifyExpectations();
}

TEST_F(HostFrameSinkManagerTest, RegisterWithExistingClient) {
  // Register the first client, bound immediately.
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);
  FlushHostAndVerifyExpectations();

  // Register a new client, bound immediately but no notification sent to the
  // service side.
  FakeHostFrameSinkClient new_client_;
  host().RegisterFrameSinkId(kFrameSinkChild1, &new_client_,
                             ReportFirstSurfaceActivation::kYes);
  FlushHostAndVerifyExpectations();

  // Invalidate the new client. The associated frame sink is now destroyed.
  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkChild1));
  host().InvalidateFrameSinkId(kFrameSinkChild1, &new_client_, {});
  FlushHostAndVerifyExpectations();
}

TEST_F(HostFrameSinkManagerTest, OnConnectionLostResetsVizTouchState) {
  // Simulate Viz sending the shared memory region.
  base::MappedReadOnlyRegion mapped_region =
      base::ReadOnlySharedMemoryRegion::Create(sizeof(VizTouchState));
  ASSERT_TRUE(mapped_region.IsValid());
  GetFrameSinkManagerClient()->OnVizTouchStateAvailable(
      std::move(mapped_region.region));

  // Initially, the mapping should be valid.
  EXPECT_TRUE(host().GetVizTouchStatePtr());

  // Simulate GPU crash.
  KillGpu();
  base::RunLoop run_loop;
  host().SetConnectionLostCallback(run_loop.QuitClosure());
  run_loop.Run();

  // The mapping should now be invalid.
  EXPECT_FALSE(host().GetVizTouchStatePtr());
}

// Verifies that the request is forwarded to Viz and that the callback runs when
// Viz reports the first non-empty frame, at most once.
TEST_F(HostFrameSinkManagerTest, NonEmptyFrameNotification) {
  RegisterFrameSinkIdForNonEmptyFrame(kFrameSinkChild1);

  bool callback_called = false;
  EXPECT_CALL(impl(), RequestNonEmptyFrameNotification(kFrameSinkChild1));
  host().RequestNonEmptyFrameNotification(
      kFrameSinkChild1,
      base::BindLambdaForTesting([&]() { callback_called = true; }));
  FlushHostAndVerifyExpectations();
  EXPECT_FALSE(callback_called);

  // The callback runs synchronously when Viz reports the non-empty frame.
  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
  EXPECT_TRUE(callback_called);

  // Any further notification for the same FrameSinkId is ignored.
  callback_called = false;
  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
  EXPECT_FALSE(callback_called);
}

// Verifies that a notification for a FrameSinkId with no pending request (e.g.
// one that was cancelled while the notification was in flight) is dropped.
TEST_F(HostFrameSinkManagerTest, NonEmptyFrameNotificationWithoutRequest) {
  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
}

// Verifies that a callback which requests another notification for the same
// FrameSinkId does not corrupt the pending callback map.
TEST_F(HostFrameSinkManagerTest, NonEmptyFrameNotificationReentrantRequest) {
  RegisterFrameSinkIdForNonEmptyFrame(kFrameSinkChild1);

  int first_count = 0;
  int second_count = 0;
  EXPECT_CALL(impl(), RequestNonEmptyFrameNotification(kFrameSinkChild1))
      .Times(2);
  host().RequestNonEmptyFrameNotification(
      kFrameSinkChild1, base::BindLambdaForTesting([&]() {
        ++first_count;
        host().RequestNonEmptyFrameNotification(
            kFrameSinkChild1,
            base::BindLambdaForTesting([&]() { ++second_count; }));
      }));

  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
  EXPECT_EQ(1, first_count);
  EXPECT_EQ(0, second_count);

  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
  EXPECT_EQ(1, first_count);
  EXPECT_EQ(1, second_count);

  FlushHostAndVerifyExpectations();
}

TEST_F(HostFrameSinkManagerTest, CancelNonEmptyFrameNotification) {
  RegisterFrameSinkIdForNonEmptyFrame(kFrameSinkChild1);

  bool callback_called = false;
  EXPECT_CALL(impl(), RequestNonEmptyFrameNotification(kFrameSinkChild1));
  host().RequestNonEmptyFrameNotification(
      kFrameSinkChild1,
      base::BindLambdaForTesting([&]() { callback_called = true; }));
  FlushHostAndVerifyExpectations();

  EXPECT_CALL(impl(), CancelNonEmptyFrameNotification(kFrameSinkChild1));
  host().CancelNonEmptyFrameNotification(kFrameSinkChild1);
  FlushHostAndVerifyExpectations();

  // A notification that was already in flight is dropped.
  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
  EXPECT_FALSE(callback_called);

  // Cancelling again is a no-op. The StrictMock fails the test if another
  // message is sent to Viz.
  host().CancelNonEmptyFrameNotification(kFrameSinkChild1);
  FlushHostAndVerifyExpectations();
}

// Once Viz has reported a non-empty frame the callback has already run, so a
// later cancellation has nothing left to cancel.
TEST_F(HostFrameSinkManagerTest, CancelAfterNonEmptyFrameIsNoOp) {
  RegisterFrameSinkIdForNonEmptyFrame(kFrameSinkChild1);

  bool callback_called = false;
  EXPECT_CALL(impl(), RequestNonEmptyFrameNotification(kFrameSinkChild1));
  host().RequestNonEmptyFrameNotification(
      kFrameSinkChild1,
      base::BindLambdaForTesting([&]() { callback_called = true; }));
  FlushHostAndVerifyExpectations();

  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
  EXPECT_TRUE(callback_called);

  // The request is already gone, so this does not reach Viz. The StrictMock
  // fails the test if it does.
  host().CancelNonEmptyFrameNotification(kFrameSinkChild1);
  FlushHostAndVerifyExpectations();
}

TEST_F(HostFrameSinkManagerTest,
       InvalidateFrameSinkIdDropsNonEmptyFrameRequest) {
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          true /* report_activation */, _));
  RegisterFrameSinkIdWithFakeClient(kFrameSinkChild1,
                                    ReportFirstSurfaceActivation::kYes);

  bool callback_called = false;
  EXPECT_CALL(impl(), RequestNonEmptyFrameNotification(kFrameSinkChild1));
  host().RequestNonEmptyFrameNotification(
      kFrameSinkChild1,
      base::BindLambdaForTesting([&]() { callback_called = true; }));
  FlushHostAndVerifyExpectations();

  // Viz drops its own request as part of invalidation, so no cancel message is
  // expected. The StrictMock fails the test if one is sent.
  EXPECT_CALL(impl(), MockInvalidateFrameSinkId(kFrameSinkChild1));
  host().InvalidateFrameSinkId(kFrameSinkChild1, &host_client_, {});
  FlushHostAndVerifyExpectations();

  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
  EXPECT_FALSE(callback_called);
}

// Verifies that a pending request is re-sent to a new Viz instance, which has
// no knowledge of requests made to the previous one.
TEST_F(HostFrameSinkManagerTest, NonEmptyFrameNotificationSurvivesGpuRestart) {
  RegisterFrameSinkIdForNonEmptyFrame(kFrameSinkChild1);

  bool callback_called = false;
  EXPECT_CALL(impl(), RequestNonEmptyFrameNotification(kFrameSinkChild1));
  host().RequestNonEmptyFrameNotification(
      kFrameSinkChild1,
      base::BindLambdaForTesting([&]() { callback_called = true; }));
  FlushHostAndVerifyExpectations();

  KillGpu();
  {
    base::RunLoop connection_lost_run_loop;
    host().SetConnectionLostCallback(connection_lost_run_loop.QuitClosure());
    connection_lost_run_loop.Run();
  }

  // RegisterAfterConnectionLoss() re-registers the FrameSinkId and re-arms the
  // request, in that order, so the client still cannot paint before Viz is
  // watching.
  ConnectToGpu();
  EXPECT_CALL(impl(), RegisterFrameSinkId(kFrameSinkChild1,
                                          false /* report_activation */, _));
  EXPECT_CALL(impl(), RequestNonEmptyFrameNotification(kFrameSinkChild1));
  FlushHostAndVerifyExpectations();

  GetFrameSinkManagerClient()->OnFirstNonEmptyFrame(kFrameSinkChild1);
  EXPECT_TRUE(callback_called);
}

TEST_F(HostFrameSinkManagerTest, ThrottlingSurvivesGpuRestart) {
  const std::vector<FrameSinkId> ids = {kFrameSinkChild1};
  const base::TimeDelta interval = base::Hertz(20);
  const base::TimeDelta global_interval = base::Hertz(30);

  EXPECT_CALL(impl(), Throttle(ids, interval));
  EXPECT_CALL(impl(), StartThrottlingAllFrameSinks(global_interval));
  host().Throttle(ids, interval);
  host().StartThrottlingAllFrameSinks(global_interval);
  FlushHostAndVerifyExpectations();

  KillGpu();
  {
    base::RunLoop connection_lost_run_loop;
    host().SetConnectionLostCallback(connection_lost_run_loop.QuitClosure());
    connection_lost_run_loop.Run();
  }

  // The new Viz instance has no throttling until the host sends it again.
  ConnectToGpu();
  EXPECT_CALL(impl(), Throttle(ids, interval));
  EXPECT_CALL(impl(), StartThrottlingAllFrameSinks(global_interval));
  FlushHostAndVerifyExpectations();
}

TEST_F(HostFrameSinkManagerTest, ThrottlingChangedWhileGpuIsDown) {
  const std::vector<FrameSinkId> ids = {kFrameSinkChild1};
  const base::TimeDelta interval = base::Hertz(20);
  const base::TimeDelta global_interval = base::Hertz(30);

  EXPECT_CALL(impl(), StartThrottlingAllFrameSinks(global_interval));
  host().StartThrottlingAllFrameSinks(global_interval);
  FlushHostAndVerifyExpectations();

  KillGpu();
  {
    base::RunLoop connection_lost_run_loop;
    host().SetConnectionLostCallback(connection_lost_run_loop.QuitClosure());
    connection_lost_run_loop.Run();
  }

  host().StopThrottlingAllFrameSinks();
  host().Throttle(ids, interval);

  // Only what is requested at reconnect is sent: the global throttle that was
  // stopped is not restored. The mock is strict, so that would fail here.
  ConnectToGpu();
  EXPECT_CALL(impl(), Throttle(ids, interval));
  FlushHostAndVerifyExpectations();
}

}  // namespace viz
