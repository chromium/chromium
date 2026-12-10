// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/render_thread_impl.h"

#include <atomic>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/threading/platform_thread.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "components/viz/common/gpu/raster_context_provider.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_capabilities.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_info.h"
#include "gpu/ipc/client/gpu_channel_host.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/viz/public/mojom/gpu.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {

class RenderThreadImplUnittest : public testing::Test {
 public:
  RenderThreadImplUnittest()
      : kCustomizableHistogram_("Histogram1"),
        kNormalHistogram_("Histogram2") {}
  ~RenderThreadImplUnittest() override {}

 protected:
  void SetUp() override {
    histogram_customizer_.custom_histograms_.clear();
    histogram_customizer_.custom_histograms_.insert(kCustomizableHistogram_);
  }
  RenderThreadImpl::HistogramCustomizer histogram_customizer_;
  const char* kCustomizableHistogram_;
  const char* kNormalHistogram_;
};

TEST_F(RenderThreadImplUnittest, CustomHistogramsWithNoNavigations) {
  // First there is no page -> no custom histograms.
  EXPECT_EQ(kCustomizableHistogram_,
            histogram_customizer_.ConvertToCustomHistogramName(
                kCustomizableHistogram_));
  EXPECT_EQ(kNormalHistogram_,
            histogram_customizer_.ConvertToCustomHistogramName(
                kNormalHistogram_));
}

TEST_F(RenderThreadImplUnittest, CustomHistogramsForOneRenderView) {
  histogram_customizer_.RenderViewNavigatedToHost("mail.google.com", 1);
  EXPECT_EQ(std::string(kCustomizableHistogram_) + ".gmail",
            histogram_customizer_.ConvertToCustomHistogramName(
                kCustomizableHistogram_));
  EXPECT_EQ(kNormalHistogram_,
            histogram_customizer_.ConvertToCustomHistogramName(
                kNormalHistogram_));
  histogram_customizer_.RenderViewNavigatedToHost("docs.google.com", 1);
  EXPECT_EQ(std::string(kCustomizableHistogram_) + ".docs",
            histogram_customizer_.ConvertToCustomHistogramName(
                kCustomizableHistogram_));
  histogram_customizer_.RenderViewNavigatedToHost("nottracked.com", 1);
  EXPECT_EQ(kCustomizableHistogram_,
            histogram_customizer_.ConvertToCustomHistogramName(
                kCustomizableHistogram_));
}

TEST_F(RenderThreadImplUnittest, CustomHistogramsForTwoRenderViews) {
  // First there is only one view.
  histogram_customizer_.RenderViewNavigatedToHost("mail.google.com", 1);
  // Second view created and it navigates to the same host -> we can have a
  // custom diagram.
  histogram_customizer_.RenderViewNavigatedToHost("mail.google.com", 2);
  EXPECT_EQ(std::string(kCustomizableHistogram_) + ".gmail",
            histogram_customizer_.ConvertToCustomHistogramName(
                kCustomizableHistogram_));
  EXPECT_EQ(kNormalHistogram_,
            histogram_customizer_.ConvertToCustomHistogramName(
                kNormalHistogram_));
  // Now the views diverge (one of them navigates to a different host) -> no
  // custom diagram.
  histogram_customizer_.RenderViewNavigatedToHost("docs.google.com", 2);
  EXPECT_EQ(kCustomizableHistogram_,
            histogram_customizer_.ConvertToCustomHistogramName(
                kCustomizableHistogram_));
  // After this point, there will never be a custom diagram again, even if the
  // view navigated back to the common host.
  histogram_customizer_.RenderViewNavigatedToHost("mail.google.com", 2);
  EXPECT_EQ(kCustomizableHistogram_,
            histogram_customizer_.ConvertToCustomHistogramName(
                kCustomizableHistogram_));
}

TEST_F(RenderThreadImplUnittest, IdentifyAlexaTop10NonGoogleSite) {
  EXPECT_TRUE(histogram_customizer_.IsAlexaTop10NonGoogleSite("www.amazon.de"));
  EXPECT_TRUE(histogram_customizer_.IsAlexaTop10NonGoogleSite("amazon.de"));
  EXPECT_TRUE(histogram_customizer_.IsAlexaTop10NonGoogleSite("amazon.co.uk"));
  EXPECT_TRUE(
      histogram_customizer_.IsAlexaTop10NonGoogleSite("jp.wikipedia.org"));
  EXPECT_TRUE(
      histogram_customizer_.IsAlexaTop10NonGoogleSite("www.facebook.com"));
  EXPECT_FALSE(histogram_customizer_.IsAlexaTop10NonGoogleSite(""));
  EXPECT_FALSE(
      histogram_customizer_.IsAlexaTop10NonGoogleSite("www.google.com"));
  EXPECT_FALSE(histogram_customizer_.IsAlexaTop10NonGoogleSite("madeup"));
}

namespace {

// Wraps a compositor thread task runner to observe DeleteSoon tasks posted by
// ContextProviderCommandBuffer::Release() from off-thread drops.
// Thread-safe: task posting delegates to the thread-safe underlying runner,
// and observation counters use std::atomic for cross-thread reads in tests.
class TrackingSingleThreadTaskRunner : public base::SingleThreadTaskRunner {
 public:
  explicit TrackingSingleThreadTaskRunner(
      scoped_refptr<base::SingleThreadTaskRunner> delegate)
      : delegate_(std::move(delegate)) {}

  bool PostDelayedTask(const base::Location& from_here,
                       base::OnceClosure task,
                       base::TimeDelta delay) override {
    return delegate_->PostDelayedTask(from_here, std::move(task), delay);
  }

  bool PostNonNestableDelayedTask(const base::Location& from_here,
                                  base::OnceClosure task,
                                  base::TimeDelta delay) override {
    return delegate_->PostNonNestableDelayedTask(
        from_here,
        base::BindOnce(
            [](scoped_refptr<TrackingSingleThreadTaskRunner> self,
               base::OnceClosure wrapped_task) {
              std::move(wrapped_task).Run();
              self->last_non_nestable_thread_id_.store(
                  base::PlatformThread::CurrentId().raw());
              self->non_nestable_task_count_.fetch_add(1);
            },
            base::WrapRefCounted(this), std::move(task)),
        delay);
  }

  bool RunsTasksInCurrentSequence() const override {
    return delegate_->RunsTasksInCurrentSequence();
  }

  int non_nestable_task_count() const {
    return non_nestable_task_count_.load();
  }

  base::PlatformThreadId last_non_nestable_thread_id() const {
    return base::PlatformThreadId(last_non_nestable_thread_id_.load());
  }

 private:
  ~TrackingSingleThreadTaskRunner() override = default;

  scoped_refptr<base::SingleThreadTaskRunner> delegate_;
  std::atomic<int> non_nestable_task_count_{0};
  std::atomic<base::PlatformThreadId::UnderlyingType>
      last_non_nestable_thread_id_{base::kInvalidThreadId.raw()};
};

struct ContextRequestResult {
  bool called = false;
  bool use_gpu_compositing = false;
  scoped_refptr<viz::RasterContextProvider> context_provider;
  scoped_refptr<gpu::SharedImageInterface> shared_image_interface;
};

}  // namespace

class VideoFrameCompositorContextCacheTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(compositor_thread_.Start());
    tracking_compositor_task_runner_ =
        base::MakeRefCounted<TrackingSingleThreadTaskRunner>(
            compositor_thread_.task_runner());
    cache_.emplace(
        base::BindRepeating(
            &VideoFrameCompositorContextCacheTest::OnEstablishGpuChannel,
            base::Unretained(this)),
        base::BindRepeating(
            &VideoFrameCompositorContextCacheTest::IsGpuCompositingDisabled,
            base::Unretained(this)),
        base::BindRepeating(
            &VideoFrameCompositorContextCacheTest::CompositorTaskRunner,
            base::Unretained(this)));
  }

  void TearDown() override {
    cache_.reset();
    pending_channel_callbacks_.clear();
    synchronous_channel_host_.reset();
    FlushCompositorThread();
    compositor_thread_.Stop();
    peer_pipes_.clear();
    FlushMainThread();
  }

  scoped_refptr<gpu::GpuChannelHost> CreateGpuChannelHost() {
    mojo::MessagePipe pipe;
    peer_pipes_.push_back(std::move(pipe.handle1));
    return gpu::GpuChannelHost::Create(
        /*channel_id=*/static_cast<int>(peer_pipes_.size()),
        viz::mojom::GpuClientType::kRenderer, gpu::GPUInfo(),
        gpu::GpuFeatureInfo(), gpu::SharedImageCapabilities(),
        std::move(pipe.handle0));
  }

  void ResolvePendingChannelRequests(scoped_refptr<gpu::GpuChannelHost> host) {
    auto callbacks = std::move(pending_channel_callbacks_);
    pending_channel_callbacks_.clear();
    for (auto& callback : callbacks) {
      std::move(callback).Run(host);
    }
  }

  void RequestAsync(
      ContextRequestResult* out_result,
      scoped_refptr<viz::RasterContextProvider> unwanted = nullptr) {
    cache_->RequestAsync(
        std::move(unwanted),
        base::BindOnce(
            [](ContextRequestResult* result, bool use_gpu_compositing,
               scoped_refptr<viz::RasterContextProvider> context_provider,
               scoped_refptr<gpu::SharedImageInterface>
                   shared_image_interface) {
              result->called = true;
              result->use_gpu_compositing = use_gpu_compositing;
              result->context_provider = std::move(context_provider);
              result->shared_image_interface =
                  std::move(shared_image_interface);
            },
            base::Unretained(out_result)));
  }

  void FlushCompositorThread() {
    base::WaitableEvent flushed;
    compositor_thread_.task_runner()->PostTask(
        FROM_HERE, base::BindOnce(&base::WaitableEvent::Signal,
                                  base::Unretained(&flushed)));
    flushed.Wait();
  }

  void FlushMainThread() {
    base::RunLoop run_loop;
    task_environment_.GetMainThreadTaskRunner()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::test::TaskEnvironment task_environment_;
  base::Thread compositor_thread_{"TestVideoFrameCompositor"};
  scoped_refptr<TrackingSingleThreadTaskRunner>
      tracking_compositor_task_runner_;
  bool is_gpu_compositing_disabled_ = false;
  int establish_channel_calls_ = 0;
  scoped_refptr<gpu::GpuChannelHost> synchronous_channel_host_;
  std::vector<RenderThreadImpl::EstablishGpuChannelCallback>
      pending_channel_callbacks_;
  std::vector<mojo::ScopedMessagePipeHandle> peer_pipes_;
  std::optional<RenderThreadImpl::VideoFrameCompositorContextCache> cache_;

 private:
  void OnEstablishGpuChannel(
      RenderThreadImpl::EstablishGpuChannelCallback callback) {
    ++establish_channel_calls_;
    if (synchronous_channel_host_) {
      std::move(callback).Run(synchronous_channel_host_);
      return;
    }
    pending_channel_callbacks_.push_back(std::move(callback));
  }

  bool IsGpuCompositingDisabled() const { return is_gpu_compositing_disabled_; }

  scoped_refptr<base::SingleThreadTaskRunner> CompositorTaskRunner() const {
    return tracking_compositor_task_runner_;
  }
};

TEST_F(VideoFrameCompositorContextCacheTest, AsyncChannelDelivery) {
  ContextRequestResult result;
  auto host = CreateGpuChannelHost();

  RequestAsync(&result);
  const bool called_before_resolve = result.called;
  ResolvePendingChannelRequests(host);

  EXPECT_FALSE(called_before_resolve);
  EXPECT_EQ(establish_channel_calls_, 1);
  EXPECT_TRUE(result.called);
  EXPECT_TRUE(result.use_gpu_compositing);
  EXPECT_NE(result.context_provider, nullptr);
  EXPECT_EQ(result.shared_image_interface, nullptr);
}

TEST_F(VideoFrameCompositorContextCacheTest, CachedProviderFastPath) {
  ContextRequestResult first_result;
  ContextRequestResult second_result;
  RequestAsync(&first_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());

  RequestAsync(&second_result);

  EXPECT_EQ(establish_channel_calls_, 1);
  EXPECT_TRUE(second_result.called);
  EXPECT_TRUE(second_result.use_gpu_compositing);
  EXPECT_EQ(second_result.context_provider, first_result.context_provider);
  EXPECT_EQ(second_result.shared_image_interface, nullptr);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       SynchronousChannelCompletionIsReentrancySafe) {
  ContextRequestResult result;
  synchronous_channel_host_ = CreateGpuChannelHost();

  RequestAsync(&result);

  EXPECT_EQ(establish_channel_calls_, 1);
  EXPECT_TRUE(result.called);
  EXPECT_TRUE(result.use_gpu_compositing);
  EXPECT_NE(result.context_provider, nullptr);
  EXPECT_EQ(result.shared_image_interface, nullptr);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       ConcurrentRequestsReuseCreatedProvider) {
  ContextRequestResult first_result;
  ContextRequestResult second_result;

  RequestAsync(&first_result);
  RequestAsync(&second_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());

  EXPECT_EQ(establish_channel_calls_, 2);
  EXPECT_TRUE(first_result.called);
  EXPECT_TRUE(second_result.called);
  EXPECT_NE(first_result.context_provider, nullptr);
  EXPECT_EQ(first_result.context_provider, second_result.context_provider);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       UnwantedProviderReplacedAndDeletedOnCompositorThread) {
  ContextRequestResult initial_result;
  ContextRequestResult replacement_result;
  RequestAsync(&initial_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());
  const viz::RasterContextProvider* stale_ptr =
      initial_result.context_provider.get();

  RequestAsync(&replacement_result, std::move(initial_result.context_provider));
  const int deletes_while_pending =
      tracking_compositor_task_runner_->non_nestable_task_count();
  ResolvePendingChannelRequests(CreateGpuChannelHost());
  FlushCompositorThread();

  EXPECT_EQ(establish_channel_calls_, 2);
  EXPECT_EQ(deletes_while_pending, 0);
  EXPECT_EQ(tracking_compositor_task_runner_->non_nestable_task_count(), 1);
  EXPECT_EQ(tracking_compositor_task_runner_->last_non_nestable_thread_id(),
            compositor_thread_.GetThreadId());
  EXPECT_NE(tracking_compositor_task_runner_->last_non_nestable_thread_id(),
            base::PlatformThread::CurrentId());
  EXPECT_NE(replacement_result.context_provider, nullptr);
  EXPECT_NE(replacement_result.context_provider.get(), stale_ptr);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       NullChannelHostFailureAllowsRetry) {
  ContextRequestResult failed_result;
  ContextRequestResult retry_result;

  RequestAsync(&failed_result);
  ResolvePendingChannelRequests(nullptr);
  RequestAsync(&retry_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());

  EXPECT_TRUE(failed_result.called);
  EXPECT_TRUE(failed_result.use_gpu_compositing);
  EXPECT_EQ(failed_result.context_provider, nullptr);
  EXPECT_EQ(failed_result.shared_image_interface, nullptr);
  EXPECT_TRUE(retry_result.called);
  EXPECT_TRUE(retry_result.use_gpu_compositing);
  EXPECT_NE(retry_result.context_provider, nullptr);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       SoftwareCompositingUsesAsyncChannelAndCachesInterface) {
  is_gpu_compositing_disabled_ = true;
  ContextRequestResult failed_result;
  ContextRequestResult first_result;
  ContextRequestResult cached_result;

  RequestAsync(&failed_result);
  ResolvePendingChannelRequests(nullptr);
  RequestAsync(&first_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());
  RequestAsync(&cached_result);

  EXPECT_EQ(establish_channel_calls_, 2);
  EXPECT_TRUE(failed_result.called);
  EXPECT_FALSE(failed_result.use_gpu_compositing);
  EXPECT_EQ(failed_result.shared_image_interface, nullptr);
  EXPECT_TRUE(first_result.called);
  EXPECT_FALSE(first_result.use_gpu_compositing);
  EXPECT_EQ(first_result.context_provider, nullptr);
  EXPECT_NE(first_result.shared_image_interface, nullptr);
  EXPECT_TRUE(cached_result.called);
  EXPECT_FALSE(cached_result.use_gpu_compositing);
  EXPECT_EQ(cached_result.shared_image_interface,
            first_result.shared_image_interface);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       LostSharedImageInterfaceIsReplacedAsync) {
  is_gpu_compositing_disabled_ = true;
  ContextRequestResult first_result;
  ContextRequestResult replacement_result;
  auto first_host = CreateGpuChannelHost();
  RequestAsync(&first_result);
  ResolvePendingChannelRequests(first_host);
  first_host->DestroyChannel();

  RequestAsync(&replacement_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());

  EXPECT_EQ(establish_channel_calls_, 2);
  EXPECT_TRUE(replacement_result.called);
  EXPECT_FALSE(replacement_result.use_gpu_compositing);
  EXPECT_NE(replacement_result.shared_image_interface, nullptr);
  EXPECT_NE(replacement_result.shared_image_interface,
            first_result.shared_image_interface);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       SoftwareFallbackEvictsCachedContextProviderOnCompositorThread) {
  ContextRequestResult gpu_result;
  ContextRequestResult software_result;
  RequestAsync(&gpu_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());
  gpu_result.context_provider.reset();
  is_gpu_compositing_disabled_ = true;

  RequestAsync(&software_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());
  FlushCompositorThread();

  EXPECT_EQ(tracking_compositor_task_runner_->non_nestable_task_count(), 1);
  EXPECT_EQ(tracking_compositor_task_runner_->last_non_nestable_thread_id(),
            compositor_thread_.GetThreadId());
  EXPECT_TRUE(software_result.called);
  EXPECT_FALSE(software_result.use_gpu_compositing);
  EXPECT_EQ(software_result.context_provider, nullptr);
  EXPECT_NE(software_result.shared_image_interface, nullptr);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       MidFlightSoftwareFallbackReusesAsyncChannelHost) {
  ContextRequestResult result;

  RequestAsync(&result);
  is_gpu_compositing_disabled_ = true;
  ResolvePendingChannelRequests(CreateGpuChannelHost());

  EXPECT_EQ(establish_channel_calls_, 1);
  EXPECT_TRUE(result.called);
  EXPECT_FALSE(result.use_gpu_compositing);
  EXPECT_EQ(result.context_provider, nullptr);
  EXPECT_NE(result.shared_image_interface, nullptr);
}

TEST_F(VideoFrameCompositorContextCacheTest,
       DestroyedDuringPendingChannelDeletesUnwantedOnCompositorThread) {
  ContextRequestResult initial_result;
  ContextRequestResult pending_result;
  RequestAsync(&initial_result);
  ResolvePendingChannelRequests(CreateGpuChannelHost());

  RequestAsync(&pending_result, std::move(initial_result.context_provider));
  cache_.reset();
  ResolvePendingChannelRequests(nullptr);
  FlushCompositorThread();

  EXPECT_FALSE(pending_result.called);
  EXPECT_EQ(tracking_compositor_task_runner_->non_nestable_task_count(), 1);
  EXPECT_EQ(tracking_compositor_task_runner_->last_non_nestable_thread_id(),
            compositor_thread_.GetThreadId());
  EXPECT_NE(tracking_compositor_task_runner_->last_non_nestable_thread_id(),
            base::PlatformThread::CurrentId());
}

}  // namespace content
