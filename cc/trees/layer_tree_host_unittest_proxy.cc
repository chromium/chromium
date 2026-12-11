// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/memory/safety_checks.h"
#include "base/test/scoped_feature_list.h"
#include "cc/base/features.h"
#include "cc/test/fake_content_layer_client.h"
#include "cc/test/fake_picture_layer.h"
#include "cc/test/layer_tree_test.h"
#include "cc/trees/layer_tree_impl.h"
#include "cc/trees/proxy_impl.h"
#include "cc/trees/proxy_main.h"
#include "cc/trees/single_thread_proxy.h"
#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && \
    PA_CONFIG(THREAD_CACHE_SUPPORTED) &&           \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
#include "partition_alloc/scheduler_loop_quarantine_support.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) &&
        // PA_CONFIG(THREAD_CACHE_SUPPORTED) &&
        // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)

namespace cc {

class LayerTreeHostProxyTest : public LayerTreeTest {
 protected:
  void SetupTree() override {
    update_check_layer_ = FakePictureLayer::Create(&client_);
    layer_tree_host()->SetRootLayer(update_check_layer_);
    LayerTreeTest::SetupTree();
    client_.set_bounds(update_check_layer_->bounds());
  }

  FakePictureLayer* update_check_layer() const {
    return update_check_layer_.get();
  }

  ProxyMain* GetProxyMain() {
    DCHECK(HasImplThread());
    return static_cast<ProxyMain*>(proxy());
  }

 private:
  FakeContentLayerClient client_;
  scoped_refptr<FakePictureLayer> update_check_layer_;
};

class LayerTreeHostProxyTestSetNeedsCommit : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestSetNeedsCommit() = default;
  LayerTreeHostProxyTestSetNeedsCommit(
      const LayerTreeHostProxyTestSetNeedsCommit&) = delete;
  ~LayerTreeHostProxyTestSetNeedsCommit() override = default;

  LayerTreeHostProxyTestSetNeedsCommit& operator=(
      const LayerTreeHostProxyTestSetNeedsCommit&) = delete;

  void BeginTest() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());

    proxy()->SetNeedsCommit();

    EXPECT_EQ(ProxyMain::COMMIT_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
  }

  void DidBeginMainFrame() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
  }

  void DidCommit() override {
    EXPECT_EQ(1, update_check_layer()->update_count());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
    EndTest();
  }
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestSetNeedsCommit);

class LayerTreeHostProxyTestSetNeedsCommitUrgent
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestSetNeedsCommitUrgent() = default;
  LayerTreeHostProxyTestSetNeedsCommitUrgent(
      const LayerTreeHostProxyTestSetNeedsCommitUrgent&) = delete;
  ~LayerTreeHostProxyTestSetNeedsCommitUrgent() override {
    features::SetIsEligibleForThrottleMainFrameTo60Hz(false);
  }

  LayerTreeHostProxyTestSetNeedsCommitUrgent& operator=(
      const LayerTreeHostProxyTestSetNeedsCommitUrgent&) = delete;

  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostProxyTest::InitializeSettings(settings);
    scoped_feature_list_.InitAndEnableFeature(
        features::kThrottleMainFrameTo60Hz);
  }

  void BeginTest() override {
    features::SetIsEligibleForThrottleMainFrameTo60Hz(false);
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_FALSE(GetProxyMain()->has_sent_urgent_commit_request());

    proxy()->SetNeedsCommit(/*urgent=*/false);
    EXPECT_EQ(ProxyMain::COMMIT_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    // When not eligible for 60Hz main frame throttling, urgent requests do not
    // post a second commit request.
    proxy()->SetNeedsCommit(/*urgent=*/true);
    EXPECT_FALSE(GetProxyMain()->has_sent_urgent_commit_request());

    features::SetIsEligibleForThrottleMainFrameTo60Hz(true);
    proxy()->SetNeedsCommit(/*urgent=*/true);
    EXPECT_TRUE(GetProxyMain()->has_sent_urgent_commit_request());
  }

  void DidBeginMainFrame() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
  }

  void DidCommit() override {
    EXPECT_EQ(1, update_check_layer()->update_count());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
    EndTest();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestSetNeedsCommitUrgent);

class LayerTreeHostProxyTestSetNeedsCommitUnthrottled
    : public LayerTreeHostProxyTest {
 public:
  LayerTreeHostProxyTestSetNeedsCommitUnthrottled() = default;
  LayerTreeHostProxyTestSetNeedsCommitUnthrottled(
      const LayerTreeHostProxyTestSetNeedsCommitUnthrottled&) = delete;
  ~LayerTreeHostProxyTestSetNeedsCommitUnthrottled() override = default;

  LayerTreeHostProxyTestSetNeedsCommitUnthrottled& operator=(
      const LayerTreeHostProxyTestSetNeedsCommitUnthrottled&) = delete;

 protected:
  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostProxyTest::InitializeSettings(settings);
    InitFeatureList();
  }

  virtual void InitFeatureList() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kThrottleRepeatedNoDamageFrames,
        {{"repeated_no_damage_frame_throttling_include_animations", "true"}});
  }

  void BeginTest() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_FALSE(GetProxyMain()->has_sent_unthrottled_commit_request());

    // Simulate being in throttled state.
    GetProxyMain()->set_consecutive_no_damage_main_frames_for_testing(360);

    // Requesting an animation or rAF commit should NOT set
    // has_sent_unthrottled_commit_request.
    proxy()->SetNeedsAnimate(BeginMainFrameReason::kAnimation);
    EXPECT_EQ(ProxyMain::ANIMATE_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_FALSE(GetProxyMain()->has_sent_unthrottled_commit_request());

    proxy()->SetNeedsAnimate(BeginMainFrameReason::kRAF);
    EXPECT_EQ(ProxyMain::ANIMATE_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_FALSE(GetProxyMain()->has_sent_unthrottled_commit_request());

    // Requesting an input commit while throttled SHOULD set
    // has_sent_unthrottled_commit_request.
    proxy()->SetNeedsAnimate(BeginMainFrameReason::kInput);
    EXPECT_EQ(ProxyMain::ANIMATE_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_TRUE(GetProxyMain()->has_sent_unthrottled_commit_request());

    proxy()->SetNeedsCommit();
    EXPECT_EQ(ProxyMain::COMMIT_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_TRUE(GetProxyMain()->has_sent_unthrottled_commit_request());
  }

  void DidBeginMainFrame() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
  }

  void DidCommit() override { EndTest(); }

  base::test::ScopedFeatureList scoped_feature_list_;
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestSetNeedsCommitUnthrottled);

class LayerTreeHostProxyTestSetNeedsCommitUnthrottledExcludesAnimations
    : public LayerTreeHostProxyTestSetNeedsCommitUnthrottled {
 protected:
  void InitFeatureList() override {
    // Use the default params, where include_animations is false.
    scoped_feature_list_.InitAndEnableFeature(
        features::kThrottleRepeatedNoDamageFrames);
  }

  void BeginTest() override {
    GetProxyMain()->set_consecutive_no_damage_main_frames_for_testing(360);

    proxy()->SetNeedsAnimate(BeginMainFrameReason::kRAF);
    EXPECT_FALSE(GetProxyMain()->has_sent_unthrottled_commit_request());

    // By default, animation requests still unthrottle.
    proxy()->SetNeedsAnimate(BeginMainFrameReason::kAnimation);
    EXPECT_TRUE(GetProxyMain()->has_sent_unthrottled_commit_request());
  }

  void DidBeginMainFrame() override {
    LayerTreeHostProxyTestSetNeedsCommitUnthrottled::DidBeginMainFrame();
    EndTest();
  }
};

MULTI_THREAD_TEST_F(
    LayerTreeHostProxyTestSetNeedsCommitUnthrottledExcludesAnimations);

class LayerTreeHostProxyTestSetNeedsAnimate : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestSetNeedsAnimate() = default;
  LayerTreeHostProxyTestSetNeedsAnimate(
      const LayerTreeHostProxyTestSetNeedsAnimate&) = delete;
  ~LayerTreeHostProxyTestSetNeedsAnimate() override = default;

  LayerTreeHostProxyTestSetNeedsAnimate& operator=(
      const LayerTreeHostProxyTestSetNeedsAnimate&) = delete;

  void BeginTest() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());

    proxy()->SetNeedsAnimate();

    EXPECT_EQ(ProxyMain::ANIMATE_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
  }

  void DidBeginMainFrame() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
    EndTest();
  }
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestSetNeedsAnimate);

class LayerTreeHostProxyTestSetNeedsUpdateLayers
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestSetNeedsUpdateLayers() = default;
  LayerTreeHostProxyTestSetNeedsUpdateLayers(
      const LayerTreeHostProxyTestSetNeedsUpdateLayers&) = delete;
  ~LayerTreeHostProxyTestSetNeedsUpdateLayers() override = default;

  LayerTreeHostProxyTestSetNeedsUpdateLayers& operator=(
      const LayerTreeHostProxyTestSetNeedsUpdateLayers&) = delete;

  void BeginTest() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());

    proxy()->SetNeedsUpdateLayers();

    EXPECT_EQ(ProxyMain::UPDATE_LAYERS_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
  }

  void DidBeginMainFrame() override {
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
  }

  void DidCommit() override {
    EXPECT_EQ(1, update_check_layer()->update_count());
    EndTest();
  }
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestSetNeedsUpdateLayers);

class LayerTreeHostProxyTestSetNeedsUpdateLayersWhileAnimating
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestSetNeedsUpdateLayersWhileAnimating() = default;
  LayerTreeHostProxyTestSetNeedsUpdateLayersWhileAnimating(
      const LayerTreeHostProxyTestSetNeedsUpdateLayersWhileAnimating&) = delete;
  ~LayerTreeHostProxyTestSetNeedsUpdateLayersWhileAnimating() override =
      default;

  LayerTreeHostProxyTestSetNeedsUpdateLayersWhileAnimating& operator=(
      const LayerTreeHostProxyTestSetNeedsUpdateLayersWhileAnimating&) = delete;

  void BeginTest() override {}

  void WillBeginMainFrame() override {
    if (layer_tree_host()->SourceFrameNumber() != 1)
      return;

    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::ANIMATE_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
    EXPECT_EQ(ProxyMain::ANIMATE_PIPELINE_STAGE,
              GetProxyMain()->final_pipeline_stage());

    proxy()->SetNeedsUpdateLayers();

    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::UPDATE_LAYERS_PIPELINE_STAGE,
              GetProxyMain()->final_pipeline_stage());
  }

  void DidBeginMainFrame() override {
    if (layer_tree_host()->SourceFrameNumber() != 2)
      return;

    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
  }

  void DidCommit() override {
    switch (layer_tree_host()->SourceFrameNumber()) {
      case 1:
        EXPECT_EQ(1, update_check_layer()->update_count());

        // Wait until the first frame is committed and we enter the desired
        // state to start the test.
        proxy()->SetNeedsAnimate();
        break;
      case 2:
        EXPECT_EQ(2, update_check_layer()->update_count());
        EndTest();
        break;
    }
  }
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestSetNeedsUpdateLayersWhileAnimating);

class LayerTreeHostProxyTestSetNeedsCommitWhileAnimating
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestSetNeedsCommitWhileAnimating() = default;
  LayerTreeHostProxyTestSetNeedsCommitWhileAnimating(
      const LayerTreeHostProxyTestSetNeedsCommitWhileAnimating&) = delete;
  ~LayerTreeHostProxyTestSetNeedsCommitWhileAnimating() override = default;

  LayerTreeHostProxyTestSetNeedsCommitWhileAnimating& operator=(
      const LayerTreeHostProxyTestSetNeedsCommitWhileAnimating&) = delete;

  void BeginTest() override {}

  void WillBeginMainFrame() override {
    if (layer_tree_host()->SourceFrameNumber() != 1)
      return;

    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::ANIMATE_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
    EXPECT_EQ(ProxyMain::ANIMATE_PIPELINE_STAGE,
              GetProxyMain()->final_pipeline_stage());

    proxy()->SetNeedsCommit();

    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::COMMIT_PIPELINE_STAGE,
              GetProxyMain()->final_pipeline_stage());
  }

  void DidBeginMainFrame() override {
    if (layer_tree_host()->SourceFrameNumber() != 2)
      return;

    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->max_requested_pipeline_stage());
    EXPECT_EQ(ProxyMain::NO_PIPELINE_STAGE,
              GetProxyMain()->current_pipeline_stage());
  }

  void DidCommit() override {
    switch (layer_tree_host()->SourceFrameNumber()) {
      case 1:
        EXPECT_EQ(1, update_check_layer()->update_count());

        // Wait until the first frame is committed and we enter the desired
        // state to start the test.
        proxy()->SetNeedsAnimate();
        break;
      case 2:
        EXPECT_EQ(2, update_check_layer()->update_count());
        EndTest();
        break;
    }
  }
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestSetNeedsCommitWhileAnimating);

class LayerTreeHostProxyTestCommitWaitsForActivation
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestCommitWaitsForActivation() = default;
  LayerTreeHostProxyTestCommitWaitsForActivation(
      const LayerTreeHostProxyTestCommitWaitsForActivation&) = delete;

  LayerTreeHostProxyTestCommitWaitsForActivation& operator=(
      const LayerTreeHostProxyTestCommitWaitsForActivation&) = delete;

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void BeginCommitOnThread(LayerTreeHostImpl* impl) override {
    if (impl->sync_tree()->source_frame_number() == 0)
      return;  // The initial commit, don't do anything here.

    // The main thread will request a commit, and may request that it does
    // not complete before activating. So make activation take a long time, to
    // verify that we waited.
    impl->BlockNotifyReadyToActivateForTesting(true);
    {
      base::AutoLock hold(activate_blocked_lock_);
      activate_blocked_ = true;
    }
    switch (impl->sync_tree()->source_frame_number()) {
      case 1: {
        // This is for case 1 in DidCommit.
        auto unblock = base::BindOnce(
            &LayerTreeHostProxyTestCommitWaitsForActivation::UnblockActivation,
            base::Unretained(this), impl);
        ImplThreadTaskRunner()->PostDelayedTask(
            FROM_HERE, std::move(unblock),
            // Use a delay to allow the main frame to start if it would. This
            // should cause failures (or flakiness) if we fail to wait for the
            // activation before starting the main frame.
            base::Milliseconds(16 * 4));
        break;
      }
      case 2:
        // This is for case 2 in DidCommit.
        // Here we don't ever unblock activation. Since the commit hasn't
        // requested to wait, we can verify that activation is blocked when the
        // commit completes (case 3 in DidCommit).
        break;
    }
  }

  void DidCommit() override {
    switch (layer_tree_host()->SourceFrameNumber()) {
      case 1:
        // Request a new commit, but DidCommit will be delayed until activation
        // completes.
        layer_tree_host()->SetNextCommitWaitsForActivation();
        layer_tree_host()->SetNeedsCommit();
        break;
      case 2: {
        base::AutoLock hold(activate_blocked_lock_);
        EXPECT_FALSE(activate_blocked_);
      }
        // Request a new commit, but DidCommit will not be delayed.
        layer_tree_host()->SetNeedsCommit();
        break;
      case 3: {
        base::AutoLock hold(activate_blocked_lock_);
        EXPECT_TRUE(activate_blocked_);
      }
        // This commit completed before unblocking activation.
        EndTest();
        break;
    }
  }

  void UnblockActivation(LayerTreeHostImpl* impl) {
    {
      base::AutoLock hold(activate_blocked_lock_);
      activate_blocked_ = false;
    }
    impl->BlockNotifyReadyToActivateForTesting(false);
  }

 private:
  base::Lock activate_blocked_lock_;
  bool activate_blocked_ = false;
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestCommitWaitsForActivation);

// Test for a corner case of main frame before activation (MFBA) and commit
// waits for activation. If a commit (with wait for activation flag set)
// is ready before the activation for a previous commit then the activation
// should not signal the completion event of the second commit.
class LayerTreeHostProxyTestCommitWaitsForActivationMFBA
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestCommitWaitsForActivationMFBA() = default;
  LayerTreeHostProxyTestCommitWaitsForActivationMFBA(
      const LayerTreeHostProxyTestCommitWaitsForActivationMFBA&) = delete;

  LayerTreeHostProxyTestCommitWaitsForActivationMFBA& operator=(
      const LayerTreeHostProxyTestCommitWaitsForActivationMFBA&) = delete;

  void InitializeSettings(LayerTreeSettings* settings) override {
    settings->main_frame_before_activation_enabled = true;
    LayerTreeHostProxyTest::InitializeSettings(settings);
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void ReadyToCommitOnThread(LayerTreeHostImpl* impl) override {
    LayerTreeImpl* sync_tree =
        impl->pending_tree() ? impl->pending_tree() : impl->active_tree();
    switch (sync_tree->source_frame_number()) {
      case -1:
        // Block the activation of the initial commit until the second main
        // frame is ready.
        impl->BlockNotifyReadyToActivateForTesting(true);
        break;
      case 0: {
        // This is the main frame with SetNextCommitWaitsForActivation().
        // Activation is currently blocked for the previous main frame (from the
        // case above). We unblock activate to allow this main frame to commit.
        auto unblock = base::BindOnce(
            &LayerTreeHostImpl::BlockNotifyReadyToActivateForTesting,
            base::Unretained(impl), false, true);
        // Post the unblock instead of doing it immediately so that the main
        // frame is fully processed by the compositor thread, and it has a full
        // opportunity to wrongly unblock the main thread.
        ImplThreadTaskRunner()->PostTask(FROM_HERE, std::move(unblock));
        // Once activation completes, we'll begin the commit for frame 1.
        break;
      }
    }
  }

  void DidActivateTreeOnThread(LayerTreeHostImpl* impl) override {
    if (impl->active_tree()->source_frame_number() == 0) {
      // The main thread requests a commit does not complete before activating.
      // So make activation take a long time, to verify that we waited.
      impl->BlockNotifyReadyToActivateForTesting(true);
      {
        base::AutoLock hold(activate_blocked_lock_);
        // Record that we've blocked activation for this frame of interest.
        activate_blocked_ = true;
      }
      // Then unblock activation eventually to complete the test. We use a
      // delay to allow the main frame to start if it would. This should cause
      // failures (or flakiness) if we fail to wait for the activation before
      // starting the main frame.
      auto unblock =
          base::BindOnce(&LayerTreeHostProxyTestCommitWaitsForActivationMFBA::
                             UnblockActivation,
                         base::Unretained(this), impl);
      ImplThreadTaskRunner()->PostDelayedTask(FROM_HERE, std::move(unblock),
                                              base::Milliseconds(16 * 4));
    }
  }

  void DidCommit() override {
    switch (layer_tree_host()->SourceFrameNumber()) {
      case 1:
        // Request a new commit, but DidCommit will be delayed until activation
        // completes.
        layer_tree_host()->SetNextCommitWaitsForActivation();
        layer_tree_host()->SetNeedsCommit();
        break;
      case 2:
        // This DidCommit should not happen until activation is done for the
        // frame.
        {
          base::AutoLock hold(activate_blocked_lock_);
          EXPECT_FALSE(activate_blocked_);
        }
        EndTest();
        break;
    }
  }

  void UnblockActivation(LayerTreeHostImpl* impl) {
    {
      base::AutoLock hold(activate_blocked_lock_);
      activate_blocked_ = false;
    }
    impl->BlockNotifyReadyToActivateForTesting(false);
  }

 private:
  base::Lock activate_blocked_lock_;
  bool activate_blocked_ = false;
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestCommitWaitsForActivationMFBA);

// Tests that SingleThreadProxy correctly reports pending animations when
// requested from the impl-side.
class LayerTreeHostProxyTestImplFrameCausesAnimatePending
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestImplFrameCausesAnimatePending() = default;
  LayerTreeHostProxyTestImplFrameCausesAnimatePending(
      const LayerTreeHostProxyTestImplFrameCausesAnimatePending&) = delete;
  LayerTreeHostProxyTestImplFrameCausesAnimatePending& operator=(
      const LayerTreeHostProxyTestImplFrameCausesAnimatePending&) = delete;

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void CommitCompleteOnThread(LayerTreeHostImpl* host_impl) override {
    switch (host_impl->sync_tree()->source_frame_number()) {
      case 0: {
        {
          DebugScopedSetMainThread main(host_impl->task_runner_provider());
          EXPECT_FALSE(proxy()->RequestedAnimatePending());
        }
        host_impl->SetNeedsOneBeginImplFrame();
        {
          DebugScopedSetMainThread main(host_impl->task_runner_provider());
          EXPECT_TRUE(proxy()->RequestedAnimatePending());
        }
        PostSetNeedsCommitToMainThread();
        break;
      }
      case 1: {
        {
          DebugScopedSetMainThread main(host_impl->task_runner_provider());
          EXPECT_FALSE(proxy()->RequestedAnimatePending());
        }
        EndTest();
        break;
      }
      default: {
        NOTREACHED();
      }
    }
  }
};

SINGLE_THREAD_TEST_F(LayerTreeHostProxyTestImplFrameCausesAnimatePending);

// Test that the SingleThreadProxy correctly records and clears commit requests
// from the impl-side.
class LayerTreeHostProxyTestNeedsCommitFromImpl
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestNeedsCommitFromImpl() = default;
  LayerTreeHostProxyTestNeedsCommitFromImpl(
      const LayerTreeHostProxyTestNeedsCommitFromImpl&) = delete;
  LayerTreeHostProxyTestNeedsCommitFromImpl& operator=(
      const LayerTreeHostProxyTestNeedsCommitFromImpl&) = delete;

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void CommitCompleteOnThread(LayerTreeHostImpl* host_impl) override {
    switch (host_impl->sync_tree()->source_frame_number()) {
      case 0: {
        host_impl->SetNeedsCommit();
        MainThreadTaskRunner()->PostTask(
            FROM_HERE,
            base::BindOnce(&LayerTreeHostProxyTestNeedsCommitFromImpl::
                               CheckCommitRequested,
                           base::Unretained(this)));
        break;
      }
      case 1: {
        MainThreadTaskRunner()->PostTask(
            FROM_HERE,
            base::BindOnce(&LayerTreeHostProxyTestNeedsCommitFromImpl::
                               CheckRequestClearedAndEnd,
                           base::Unretained(this)));
        break;
      }
      default: {
        NOTREACHED();
      }
    }
  }

  void CheckCommitRequested() { EXPECT_TRUE(proxy()->CommitRequested()); }

  void CheckRequestClearedAndEnd() {
    EXPECT_FALSE(proxy()->CommitRequested());
    EndTest();
  }
};

SINGLE_THREAD_TEST_F(LayerTreeHostProxyTestNeedsCommitFromImpl);

// Test that a commit is correctly delayed but is not lost when turning
// invisible, and after turning visible, the commit is executed.
// This is a regression test for https://crbug.com/890008
class LayerTreeHostProxyTestDelayedCommitDueToVisibility
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestDelayedCommitDueToVisibility() = default;
  LayerTreeHostProxyTestDelayedCommitDueToVisibility(
      const LayerTreeHostProxyTestDelayedCommitDueToVisibility&) = delete;
  ~LayerTreeHostProxyTestDelayedCommitDueToVisibility() override = default;

  LayerTreeHostProxyTestDelayedCommitDueToVisibility& operator=(
      const LayerTreeHostProxyTestDelayedCommitDueToVisibility&) = delete;

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void WillSendBeginMainFrameOnThread(LayerTreeHostImpl*) override {
    if (!set_invisible_once_) {
      set_invisible_once_ = true;
      PostSetVisibleToMainThread(false);
    }
  }

  void BeginMainFrameAbortedOnThread(
      LayerTreeHostImpl*,
      CommitEarlyOutReason reason,
      bool /* did_sync_scroll_and_viewport */) override {
    EXPECT_EQ(CommitEarlyOutReason::kAbortedNotVisible, reason);
    PostSetVisibleToMainThread(true);
  }

  void DidCommit() override { EndTest(); }

 private:
  bool set_invisible_once_ = false;
};

SINGLE_AND_MULTI_THREAD_TEST_F(
    LayerTreeHostProxyTestDelayedCommitDueToVisibility);

class LayerTreeHostProxyTestRequestImmediateBeginMainFrame
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestRequestImmediateBeginMainFrame() {
    feature_list_.InitAndEnableFeature(features::kSendEarlyFinalBeginMainFrame);
  }
  ~LayerTreeHostProxyTestRequestImmediateBeginMainFrame() override = default;

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void WillSendBeginMainFrameOnThread(LayerTreeHostImpl* host_impl) override {
    if (!requested_) {
      requested_ = true;
      MainThreadTaskRunner()->PostTask(
          FROM_HERE,
          base::BindOnce(&LayerTreeHost::RequestImmediateBeginMainFrame,
                         base::Unretained(layer_tree_host())));
    }
  }

  void DidSendEarlyFinalBeginMainFrameOnThread(
      LayerTreeHostImpl* host_impl) override {
    received_ = true;
  }

  void DidCommit() override {
    if (received_) {
      EndTest();
    }
  }

  void AfterTest() override { EXPECT_TRUE(received_); }

 private:
  base::test::ScopedFeatureList feature_list_;
  bool requested_ = false;
  bool received_ = false;
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestRequestImmediateBeginMainFrame);

// Tests killswitch disables RequestImmediateBeginMainFrame.
class LayerTreeHostProxyTestRequestImmediateBeginMainFrameDisabled
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestRequestImmediateBeginMainFrameDisabled() {
    feature_list_.InitAndDisableFeature(
        features::kSendEarlyFinalBeginMainFrame);
  }
  ~LayerTreeHostProxyTestRequestImmediateBeginMainFrameDisabled() override =
      default;

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void WillSendBeginMainFrameOnThread(LayerTreeHostImpl* host_impl) override {
    if (!requested_) {
      requested_ = true;
      MainThreadTaskRunner()->PostTask(
          FROM_HERE,
          base::BindOnce(&LayerTreeHost::RequestImmediateBeginMainFrame,
                         base::Unretained(layer_tree_host())));
    }
  }

  void DidSendEarlyFinalBeginMainFrameOnThread(
      LayerTreeHostImpl* host_impl) override {
    received_ = true;
  }

  void DidCommit() override { EndTest(); }

  void AfterTest() override { EXPECT_FALSE(received_); }

 private:
  base::test::ScopedFeatureList feature_list_;
  bool requested_ = false;
  bool received_ = false;
};

MULTI_THREAD_TEST_F(
    LayerTreeHostProxyTestRequestImmediateBeginMainFrameDisabled);

// Verify that when a primary BeginMainFrame is READY_TO_COMMIT but blocked from
// committing by an unactivated impl-side pending tree, a secondary
// BeginMainFrame is not sent (which would block the main thread in
// LayerTreeHost::AnimateLayers() waiting for the primary commit to complete).
class LayerTreeHostProxyTestMainFrameBeforeCommitBlockedByImplSidePendingTree
    : public LayerTreeHostProxyTest {
 protected:
  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DidActivateTreeOnThread(LayerTreeHostImpl* host_impl) override {
    if (host_impl->active_tree()->source_frame_number() == 0 &&
        !invalidated_once_) {
      invalidated_once_ = true;
      // Block activation of the pending tree created by impl-side invalidation
      // so that the next main-thread commit cannot finish committing yet.
      host_impl->BlockNotifyReadyToActivateForTesting(true);
      host_impl->RequestImplSideInvalidationForRerasterTiling();
    }
  }

  void DidInvalidateContentOnImplSide(LayerTreeHostImpl* host_impl) override {
    // Now has_pending_tree_ is true and current_pending_tree_is_impl_side_ is
    // true. Start main frame 1.
    PostSetNeedsCommitToMainThread();
  }

  void DidBeginMainFrame() override {
    if (layer_tree_host()->SourceFrameNumber() == 2) {
      // Request another main frame (frame 2) so needs_begin_main_frame_ is true
      // when frame 1 becomes READY_TO_COMMIT.
      proxy()->SetNeedsCommit();
    }
  }

  void ReadyToCommitOnThread(LayerTreeHostImpl* host_impl) override {
    if (host_impl->active_tree()->source_frame_number() == 0 &&
        !ready_to_commit_frame_1_) {
      ready_to_commit_frame_1_ = true;
      // Request another impl frame while frame 1 is READY_TO_COMMIT and
      // blocked by the impl-side pending tree.
      host_impl->SetNeedsOneBeginImplFrame();
    }
  }

  void WillBeginImplFrameOnThread(LayerTreeHostImpl* host_impl,
                                  const viz::BeginFrameArgs& args,
                                  bool has_damage) override {
    if (ready_to_commit_frame_1_ && !unblock_posted_) {
      unblock_posted_ = true;
      // Post a task to the main thread after this impl frame processes
      // scheduled actions. If a secondary BeginMainFrame were sent while frame
      // 1 is stuck in READY_TO_COMMIT, the main thread would block inside
      // LayerTreeHost::AnimateLayers() -> WaitForCommitCompletion() and never
      // run this task to unblock activation.
      ImplThreadTaskRunner()->PostTask(
          FROM_HERE,
          base::BindOnce(
              &LayerTreeHostProxyTestMainFrameBeforeCommitBlockedByImplSidePendingTree::
                  PostMainThreadCheckBeforeUnblock,
              base::Unretained(this), host_impl));
    }
  }

  void PostMainThreadCheckBeforeUnblock(LayerTreeHostImpl* host_impl) {
    MainThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &LayerTreeHostProxyTestMainFrameBeforeCommitBlockedByImplSidePendingTree::
                VerifyMainThreadNotBlockedAndUnblockActivation,
            base::Unretained(this), host_impl));
  }

  void VerifyMainThreadNotBlockedAndUnblockActivation(
      LayerTreeHostImpl* host_impl) {
    // Frame 1's commit is still in flight on the impl thread (WillCommit() has
    // already incremented SourceFrameNumber() to 2), and the main thread is
    // responsive (not blocked inside AnimateLayers() for frame 2).
    EXPECT_TRUE(layer_tree_host()->in_commit());
    EXPECT_EQ(2, layer_tree_host()->SourceFrameNumber());
    ImplThreadTaskRunner()->PostTask(
        FROM_HERE,
        base::BindOnce(&LayerTreeHostImpl::BlockNotifyReadyToActivateForTesting,
                       base::Unretained(host_impl), false, true));
  }

  void DidCommit() override {
    if (layer_tree_host()->SourceFrameNumber() == 3) {
      EndTest();
    }
  }

 private:
  bool invalidated_once_ = false;
  bool ready_to_commit_frame_1_ = false;
  bool unblock_posted_ = false;
};

MULTI_THREAD_TEST_F(
    LayerTreeHostProxyTestMainFrameBeforeCommitBlockedByImplSidePendingTree);

class LayerTreeHostProxyTestNotifyOutOfBandFrame
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestNotifyOutOfBandFrame() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kThrottleRepeatedNoDamageFrames);
  }

  void BeginTest() override { PostSetNeedsCommitToMainThread(); }

  void DidCommit() override {
    if (layer_tree_host()->SourceFrameNumber() == 1) {
      // Trigger an animate-only BeginMainFrame with no layer updates so it
      // aborts with kFinishedNoUpdates.
      proxy()->SetNeedsAnimate();
    }
  }

  void BeginMainFrame(const viz::BeginFrameArgs& args) override {
    if (layer_tree_host()->SourceFrameNumber() == 1) {
      layer_tree_host()->NotifyOutOfBandFrame();
    }
  }

  void BeginMainFrameAbortedOnThread(
      LayerTreeHostImpl* host_impl,
      CommitEarlyOutReason reason,
      bool scroll_and_viewport_changes_synced) override {
    EXPECT_EQ(CommitEarlyOutReason::kFinishedNoUpdates, reason);
    EndTest();
  }

  void AfterTest() override {
    EXPECT_TRUE(layer_tree_host()->TakeHasOutOfBandFrameForTesting());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

MULTI_THREAD_TEST_F(LayerTreeHostProxyTestNotifyOutOfBandFrame);

class LayerTreeHostProxyTestUiCompositorSafetyChecksBase
    : public LayerTreeHostProxyTest {
 protected:
  LayerTreeHostProxyTestUiCompositorSafetyChecksBase(bool is_layer_tree_for_ui,
                                                     bool enable_feature,
                                                     int expected_delta)
      : is_layer_tree_for_ui_(is_layer_tree_for_ui),
        expected_delta_(expected_delta) {
    scoped_feature_list_.InitWithFeatureState(
        features::kExcludeUiCompositorCommitAndDrawFromSafetyChecks,
        enable_feature);
  }

  void InitializeSettings(LayerTreeSettings* settings) override {
    LayerTreeHostProxyTest::InitializeSettings(settings);
    settings->is_layer_tree_for_ui = is_layer_tree_for_ui_;
  }

  void BeginTest() override {
    // Ensure the thread-local `ThreadCache` is initialized before reading
    // `PausedCount()`.
    std::make_unique<int>(0).reset();
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && \
    PA_CONFIG(THREAD_CACHE_SUPPORTED) &&           \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
    const int paused_before = GetQuarantinePausedCount();
    {
      base::ScopedSafetyChecksExclusion test_exclusion;
      ASSERT_EQ(GetQuarantinePausedCount(), paused_before + 1);
    }
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) &&
        // PA_CONFIG(THREAD_CACHE_SUPPORTED) &&
        // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
    PostSetNeedsCommitToMainThread();
  }

  void BeginMainFrame(const viz::BeginFrameArgs& args) override {
    main_frame_paused_count_ = GetQuarantinePausedCount();
  }
  void UpdateLayerTreeHost() override {
    ExpectQuarantinePausedCount(main_frame_paused_count_);
  }
  void BeginCommitOnThread(LayerTreeHostImpl* host_impl) override {
    saw_commit_ = true;
    ExpectQuarantinePausedCount(main_frame_paused_count_ + expected_delta_);
  }
  void CommitCompleteOnThread(LayerTreeHostImpl* host_impl) override {
    saw_post_commit_ = true;
    ExpectQuarantinePausedCount(main_frame_paused_count_ + expected_delta_);
  }
  void DidBeginMainFrame() override {
    ExpectQuarantinePausedCount(main_frame_paused_count_);
  }
  void DidCommit() override {
    ExpectQuarantinePausedCount(main_frame_paused_count_);
  }
  void DrawLayersOnThread(LayerTreeHostImpl* host_impl) override {
    saw_draw_ = true;
    draw_paused_count_ = GetQuarantinePausedCount();
  }
  void DidCommitAndDrawFrame() override {
    ExpectQuarantinePausedCount(draw_paused_count_ - expected_delta_);
    EndTest();
  }
  void AfterTest() override {
    EXPECT_TRUE(saw_commit_ && saw_post_commit_ && saw_draw_);
  }

 private:
  static int GetQuarantinePausedCount() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && \
    PA_CONFIG(THREAD_CACHE_SUPPORTED) &&           \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
    return partition_alloc::internal::
        ScopedSchedulerLoopQuarantineBranchAccessorForTesting(
               allocator_shim::internal::PartitionAllocMalloc::Allocator())
            .PausedCount();
#else
    return 0;
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) &&
        // PA_CONFIG(THREAD_CACHE_SUPPORTED) &&
        // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  }

  static void ExpectQuarantinePausedCount([[maybe_unused]] int expected_count) {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && \
    PA_CONFIG(THREAD_CACHE_SUPPORTED) &&           \
    !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
    EXPECT_EQ(GetQuarantinePausedCount(), expected_count);
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) &&
        // PA_CONFIG(THREAD_CACHE_SUPPORTED) &&
        // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  }

  const bool is_layer_tree_for_ui_;
  const int expected_delta_;
  int main_frame_paused_count_ = 0;
  int draw_paused_count_ = 0;
  bool saw_commit_ = false;
  bool saw_post_commit_ = false;
  bool saw_draw_ = false;
  base::test::ScopedFeatureList scoped_feature_list_;
};

class LayerTreeHostProxyTestUiCompositorSafetyChecksExcluded
    : public LayerTreeHostProxyTestUiCompositorSafetyChecksBase {
 protected:
  LayerTreeHostProxyTestUiCompositorSafetyChecksExcluded()
      : LayerTreeHostProxyTestUiCompositorSafetyChecksBase(true, true, 1) {}
};
SINGLE_THREAD_TEST_F(LayerTreeHostProxyTestUiCompositorSafetyChecksExcluded);

class LayerTreeHostProxyTestUiCompositorSafetyChecksDefaultActive
    : public LayerTreeHostProxyTestUiCompositorSafetyChecksBase {
 protected:
  LayerTreeHostProxyTestUiCompositorSafetyChecksDefaultActive()
      : LayerTreeHostProxyTestUiCompositorSafetyChecksBase(true, false, 0) {}
};
SINGLE_THREAD_TEST_F(
    LayerTreeHostProxyTestUiCompositorSafetyChecksDefaultActive);

class LayerTreeHostProxyTestNonUiCompositorSafetyChecksActive
    : public LayerTreeHostProxyTestUiCompositorSafetyChecksBase {
 protected:
  LayerTreeHostProxyTestNonUiCompositorSafetyChecksActive()
      : LayerTreeHostProxyTestUiCompositorSafetyChecksBase(false, true, 0) {}
};
SINGLE_THREAD_TEST_F(LayerTreeHostProxyTestNonUiCompositorSafetyChecksActive);

}  // namespace cc
