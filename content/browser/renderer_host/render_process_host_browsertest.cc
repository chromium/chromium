// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/render_process_host.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/process/process_metrics.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/threading/hang_watcher.h"
#include "base/timer/elapsed_timer.h"
#include "build/build_config.h"
#include "components/services/storage/public/cpp/buckets/bucket_locator.h"
#include "components/viz/host/gpu_client.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_host_manager.h"
#include "content/browser/renderer_host/render_frame_proxy_host.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/renderer_host/render_process_host_internal_observer.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/child_process.mojom.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/features.h"
#include "content/common/pseudonymization_salt.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/child_process_launcher_utils.h"
#include "content/public/browser/gpu_utils.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host_creation_observer.h"
#include "content/public/browser/render_process_host_observer.h"
#include "content/public/browser/spare_render_process_host_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/pseudonymization_util.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/browsing_data_remover_test_util.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/test_frame_navigation_observer.h"
#include "content/public/test/test_service.mojom.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/shell/browser/shell_browser_context.h"
#include "content/shell/browser/shell_browser_main_parts.h"
#include "content/shell/common/render_frame_test_helper.mojom.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "content/test/storage_partition_test_helpers.h"
#include "media/base/media_switches.h"
#include "media/base/test_data_util.h"
#include "media/mojo/buildflags.h"
#include "media/mojo/mojom/video_decoder.mojom.h"
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/metrics/public/mojom/ukm_interface.mojom.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/document_isolation_policy.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/chrome_debug_urls.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/renderer_process_security_state.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/cache_storage/cache_storage.mojom.h"
#include "third_party/blink/public/mojom/filesystem/file_system.mojom.h"
#include "third_party/blink/public/mojom/locks/lock_manager.mojom.h"
#include "third_party/blink/public/mojom/quota/quota_manager_host.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_WIN)
#include "base/features.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "components/app_launch_prefetch/app_launch_prefetch.h"
#include "mojo/public/cpp/platform/platform_handle_security_util_win.h"
#include "sandbox/policy/switches.h"
#endif

using testing::_;
using testing::Contains;
using testing::InSequence;
using testing::Mock;
using testing::Not;
using testing::StrictMock;
using testing::Test;

namespace content {

namespace {

#if BUILDFLAG(IS_WIN)
constexpr char kTestPrefetchMarkerSwitch[] = "test-renderer-prefetch-marker";

class PrefetchTypeRecordingContentBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  void AppendExtraCommandLineSwitches(base::CommandLine* command_line,
                                      int child_process_id) override {
    ContentBrowserTestContentBrowserClient::AppendExtraCommandLineSwitches(
        command_line, child_process_id);
    if (command_line->GetSwitchValueASCII(switches::kProcessType) ==
        switches::kRendererProcess) {
      command_line->AppendSwitch(kTestPrefetchMarkerSwitch);
    }
  }

  app_launch_prefetch::SubprocessType GetRendererSubprocessType(
      const base::CommandLine& command_line) override {
    saw_extra_switch_ = command_line.HasSwitch(kTestPrefetchMarkerSwitch);
    base_default_type_ =
        ContentBrowserTestContentBrowserClient::GetRendererSubprocessType(
            command_line);
    return override_type_.value_or(base_default_type_.value());
  }

  void set_override_type(app_launch_prefetch::SubprocessType type) {
    override_type_ = type;
  }

  std::optional<bool> saw_extra_switch() const { return saw_extra_switch_; }
  std::optional<app_launch_prefetch::SubprocessType> base_default_type() const {
    return base_default_type_;
  }

 private:
  std::optional<app_launch_prefetch::SubprocessType> override_type_;
  std::optional<bool> saw_extra_switch_;
  std::optional<app_launch_prefetch::SubprocessType> base_default_type_;
};
#endif  // BUILDFLAG(IS_WIN)

// Similar to net::test_server::DelayedHttpResponse, but the delay is resolved
// through Resolver.
class DelayedHttpResponseWithResolver final
    : public net::test_server::BasicHttpResponse {
 public:
  class Resolver final : public base::RefCountedThreadSafe<Resolver> {
   public:
    void Resolve() {
      base::AutoLock auto_lock(lock_);
      DCHECK(!resolved_);
      resolved_ = true;

      if (!task_runner_) {
        return;
      }

      for (auto& response : response_closures_)
        task_runner_->PostTask(FROM_HERE, std::move(response));

      response_closures_.clear();
    }

    void Add(base::OnceClosure response) {
      base::AutoLock auto_lock(lock_);

      if (resolved_) {
        std::move(response).Run();
        return;
      }

      scoped_refptr<base::SingleThreadTaskRunner> task_runner =
          base::SingleThreadTaskRunner::GetCurrentDefault();
      if (task_runner_) {
        DCHECK_EQ(task_runner_, task_runner);
      } else {
        task_runner_ = std::move(task_runner);
      }

      response_closures_.push_back(std::move(response));
    }

   private:
    friend class base::RefCountedThreadSafe<Resolver>;
    ~Resolver() = default;

    base::Lock lock_;

    std::vector<base::OnceClosure> response_closures_;
    bool resolved_ GUARDED_BY(lock_) = false;
    scoped_refptr<base::SingleThreadTaskRunner> task_runner_ GUARDED_BY(lock_);
  };

  explicit DelayedHttpResponseWithResolver(scoped_refptr<Resolver> resolver)
      : resolver_(std::move(resolver)) {}

  DelayedHttpResponseWithResolver(const DelayedHttpResponseWithResolver&) =
      delete;
  DelayedHttpResponseWithResolver& operator=(
      const DelayedHttpResponseWithResolver&) = delete;

  void SendResponse(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) override {
    resolver_->Add(base::BindOnce(
        &net::test_server::HttpResponseDelegate::SendHeadersContentAndFinish,
        delegate, code(), GetHttpReasonPhrase(code()), BuildHeaders(),
        content()));
  }

 private:
  const scoped_refptr<Resolver> resolver_;
};

std::unique_ptr<net::test_server::HttpResponse> HandleBeacon(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/beacon")
    return nullptr;
  return std::make_unique<net::test_server::BasicHttpResponse>();
}

std::unique_ptr<net::test_server::HttpResponse> HandleHungBeacon(
    const base::RepeatingClosure& on_called,
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/beacon")
    return nullptr;
  if (on_called) {
    on_called.Run();
  }
  return std::make_unique<net::test_server::HungResponse>();
}

std::unique_ptr<net::test_server::HttpResponse> HandleHungBeaconWithResolver(
    scoped_refptr<DelayedHttpResponseWithResolver::Resolver> resolver,
    const net::test_server::HttpRequest& request) {
  if (request.relative_url != "/beacon")
    return nullptr;
  return std::make_unique<DelayedHttpResponseWithResolver>(std::move(resolver));
}

}  // namespace

class RenderProcessHostTestBase : public ContentBrowserTest,
                                  public RenderProcessHostObserver {
 public:
  RenderProcessHostTestBase() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        switches::kAutoplayPolicy,
        switches::autoplay::kNoUserGestureRequiredPolicy);
  }

  void SetUpOnMainThread() override {
    // Support multiple sites on the test server.
    host_resolver()->AddRule("*", "127.0.0.1");
  }

  void SetVisibleClients(RenderProcessHost* process, int32_t visible_clients) {
    RenderProcessHostImpl* impl = static_cast<RenderProcessHostImpl*>(process);
    impl->visible_clients_ = visible_clients;
    impl->UpdateProcessPriority();
  }

 protected:
  void AppendRendererCommandLine(RenderProcessHost& process,
                                 base::CommandLine& command_line) {
    static_cast<RenderProcessHostImpl&>(process).AppendRendererCommandLine(
        &command_line);
  }
  bool RendererHasCapability(RenderFrameHost* frame,
                             blink::RendererProcessCapability capability) {
    mojo::Remote<mojom::RenderFrameTestHelper> remote;
    frame->GetRemoteInterfaces()->GetInterface(
        remote.BindNewPipeAndPassReceiver());
    base::test::TestFuture<bool> future;
    remote->HasRendererProcessCapability(static_cast<uint32_t>(capability),
                                         future.GetCallback());
    return future.Get();
  }

  bool CanBindUkmRecorderFactory(RenderProcessHost* process) const {
    mojo::Remote<ukm::mojom::UkmRecorderFactory> factory;
    static_cast<RenderProcessHostImpl*>(process)
        ->io_thread_host_impl_
        ->AsyncCall(&mojom::ChildProcessHost::BindHostReceiver)
        .WithArgs(
            mojo::GenericPendingReceiver(factory.BindNewPipeAndPassReceiver()));
    factory.FlushForTesting();
    if (!factory.is_connected()) {
      return false;
    }
    mojo::Remote<ukm::mojom::UkmRecorderInterface> recorder;
    factory->CreateUkmRecorder(recorder.BindNewPipeAndPassReceiver());
    recorder.FlushForTesting();
    return recorder.is_connected();
  }

  void SetProcessExitCallback(RenderProcessHost* rph,
                              base::OnceClosure callback) {
    Observe(rph);
    process_exit_callback_ = std::move(callback);
  }

  void Observe(RenderProcessHost* rph) {
    DCHECK(!observation_.IsObserving());
    observation_.Observe(rph);
  }

  // RenderProcessHostObserver:
  void RenderProcessExited(RenderProcessHost* host,
                           const ChildProcessTerminationInfo& info) override {
    ++process_exits_;
    if (process_exit_callback_)
      std::move(process_exit_callback_).Run();
  }
  void RenderProcessHostDestroyed(RenderProcessHost* host) override {
    ++host_destructions_;
    observation_.Reset();
  }
  void WaitUntilProcessExits(int target) {
    while (process_exits_ < target)
      base::RunLoop().RunUntilIdle();
  }

  base::ScopedObservation<RenderProcessHost, RenderProcessHostObserver>
      observation_{this};
  int process_exits_ = 0;
  int host_destructions_ = 0;
  base::OnceClosure process_exit_callback_;
};

IN_PROC_BROWSER_TEST_F(RenderProcessHostTestBase,
                       RendererProcessCapabilityGrantsReachRenderer) {
  ASSERT_TRUE(NavigateToURL(shell(), GURL("data:text/html,capabilities")));
  RenderFrameHost* frame = shell()->web_contents()->GetPrimaryMainFrame();
  RenderProcessHost* process = frame->GetProcess();

  EXPECT_FALSE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSAllowedForProcess));
  process->GrantRendererProcessCapability(
      blink::RendererProcessCapability::kMojoJSAllowedForProcess);
  EXPECT_TRUE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSAllowedForProcess));

  EXPECT_FALSE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSTestAllowedForProcess));
  process->GrantRendererProcessCapability(
      blink::RendererProcessCapability::kMojoJSTestAllowedForProcess);

  EXPECT_TRUE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSAllowedForProcess));
  EXPECT_TRUE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSTestAllowedForProcess));
}

IN_PROC_BROWSER_TEST_F(
    RenderProcessHostTestBase,
    RendererProcessCapabilityGrantsPreservedBeforeInitAndAcrossRestart) {
  RenderProcessHost* process =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_FALSE(process->IsInitializedAndNotDead());

  // Grant a capability before Init() has been called on `process`.
  process->GrantRendererProcessCapability(
      blink::RendererProcessCapability::kMojoJSAllowedForProcess);

  ASSERT_TRUE(NavigateToURL(shell(), GURL("data:text/html,before_init_grant")));
  RenderFrameHost* frame = shell()->web_contents()->GetPrimaryMainFrame();
  ASSERT_EQ(process, frame->GetProcess());
  EXPECT_TRUE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSAllowedForProcess));
  EXPECT_FALSE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSTestAllowedForProcess));

  // Terminate the renderer process, grant another capability while the host is
  // dead, and re-initialize the same RenderProcessHost.
  {
    RenderProcessHostWatcher exit_observer(
        process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    process->Shutdown(0);
    exit_observer.Wait();
  }
  ASSERT_FALSE(process->IsInitializedAndNotDead());

  process->GrantRendererProcessCapability(
      blink::RendererProcessCapability::kMojoJSTestAllowedForProcess);

  TestNavigationObserver reload_observer(shell()->web_contents());
  shell()->web_contents()->GetController().Reload(ReloadType::NORMAL,
                                                  /*check_for_repost=*/false);
  reload_observer.Wait();
  ASSERT_TRUE(reload_observer.last_navigation_succeeded());

  frame = shell()->web_contents()->GetPrimaryMainFrame();
  ASSERT_EQ(process, frame->GetProcess());
  EXPECT_TRUE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSAllowedForProcess));
  EXPECT_TRUE(RendererHasCapability(
      frame, blink::RendererProcessCapability::kMojoJSTestAllowedForProcess));
}

// A ContentBrowserClient that can wait for calls to
// `blink::mojom::KeepAliveHandle`.
class KeepAliveHandleContentBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  explicit KeepAliveHandleContentBrowserClient(base::OnceClosure callback) {
    started_callback_ = std::move(callback);
  }
  void OnKeepaliveRequestStarted(BrowserContext* browser_context) override {
    ContentBrowserTestContentBrowserClient::OnKeepaliveRequestStarted(
        browser_context);
    CHECK(started_callback_);
    GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                        std::move(started_callback_));
  }

 private:
  base::OnceClosure started_callback_;
};

class RenderProcessHostTest : public RenderProcessHostTestBase,
                              public ::testing::WithParamInterface<bool> {
 public:
  RenderProcessHostTest() = default;

  void SetUp() override {
    if (IsKeepAliveInBrowserMigrationEnabled()) {
      feature_list_.InitAndEnableFeature(
          blink::features::kKeepAliveInBrowserMigration);
    } else {
      feature_list_.InitAndDisableFeature(
          blink::features::kKeepAliveInBrowserMigration);
    }
    RenderProcessHostTestBase::SetUp();
  }

 protected:
  bool IsKeepAliveInBrowserMigrationEnabled() { return GetParam(); }

  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    RenderProcessHostTest,
    testing::Values(false, true),
    [](const testing::TestParamInfo<RenderProcessHostTest::ParamType>& info) {
      return info.param ? "KeepAliveInBrowserMigration" : "Default";
    });

IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, GuestsAreNotSuitableHosts) {
  // Set max renderers to 1 to force running out of processes.
  RenderProcessHost::SetMaxRendererProcessCount(1);

  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  // Make it believe it's a guest.
  static_cast<RenderProcessHostImpl*>(rph)->SetForGuestsOnlyForTesting();
  EXPECT_EQ(1, RenderProcessHost::GetCurrentRenderProcessCountForTesting());

  // Navigate to a different page.
  GURL::Replacements replace_host;
  replace_host.SetHostStr("localhost");
  GURL another_url = embedded_test_server()->GetURL("/simple_page.html");
  another_url = another_url.ReplaceComponents(replace_host);
  EXPECT_TRUE(NavigateToURL(CreateBrowser(), another_url));

  // Expect that we got another process (the guest renderer was not reused).
  EXPECT_EQ(2, RenderProcessHost::GetCurrentRenderProcessCountForTesting());
}

class ShellCloser : public RenderProcessHostObserver {
 public:
  ShellCloser(Shell* shell, std::string* logging_string)
      : shell_(shell), logging_string_(logging_string) {}

 protected:
  // RenderProcessHostObserver:
  void RenderProcessExited(RenderProcessHost* host,
                           const ChildProcessTerminationInfo& info) override {
    logging_string_->append("ShellCloser::RenderProcessExited ");
    Shell* shell = shell_;
    shell_ = nullptr;
    shell->Close();
  }

  void RenderProcessHostDestroyed(RenderProcessHost* host) override {
    logging_string_->append("ShellCloser::RenderProcessHostDestroyed ");
  }

  raw_ptr<Shell> shell_ = nullptr;
  raw_ptr<std::string> logging_string_;
};

class ObserverLogger : public RenderProcessHostObserver {
 public:
  explicit ObserverLogger(std::string* logging_string)
      : logging_string_(logging_string), host_destroyed_(false) {}

  bool host_destroyed() { return host_destroyed_; }

 protected:
  // RenderProcessHostObserver:
  void RenderProcessExited(RenderProcessHost* host,
                           const ChildProcessTerminationInfo& info) override {
    logging_string_->append("ObserverLogger::RenderProcessExited ");
  }

  void RenderProcessHostDestroyed(RenderProcessHost* host) override {
    logging_string_->append("ObserverLogger::RenderProcessHostDestroyed ");
    host_destroyed_ = true;
  }

  raw_ptr<std::string> logging_string_;
  bool host_destroyed_;
};

// Flaky on Android. http://crbug.com/759514.
// TODO(crbug.com/440535492): Flaky on Win dbg. Re-enable this test.
#if BUILDFLAG(IS_ANDROID) || (BUILDFLAG(IS_WIN) && !defined(NDEBUG))
#define MAYBE_AllProcessExitedCallsBeforeAnyHostDestroyedCalls \
  DISABLED_AllProcessExitedCallsBeforeAnyHostDestroyedCalls
#else
#define MAYBE_AllProcessExitedCallsBeforeAnyHostDestroyedCalls \
  AllProcessExitedCallsBeforeAnyHostDestroyedCalls
#endif
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       MAYBE_AllProcessExitedCallsBeforeAnyHostDestroyedCalls) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));

  std::string logging_string;
  ShellCloser shell_closer(shell(), &logging_string);
  ObserverLogger observer_logger(&logging_string);
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();

  // Ensure that the ShellCloser observer is first, so that it will have first
  // dibs on the ProcessExited callback.
  base::ScopedObservation<RenderProcessHost, RenderProcessHostObserver>
      observation_1(&shell_closer);
  base::ScopedObservation<RenderProcessHost, RenderProcessHostObserver>
      observation_2(&observer_logger);
  observation_1.Observe(rph);
  observation_2.Observe(rph);

  // This will crash the render process, and start all the callbacks.
  // We can't use NavigateToURL here since it accesses the shell() after
  // navigating, which the shell_closer deletes.
  ScopedAllowRendererCrashes scoped_allow_renderer_crashes(shell());
  NavigateToURLBlockUntilNavigationsComplete(shell(),
                                             GURL(blink::kChromeUICrashURL), 1);

  // The key here is that all the RenderProcessExited callbacks precede all the
  // RenderProcessHostDestroyed callbacks.
  EXPECT_EQ(
      "ShellCloser::RenderProcessExited "
      "ObserverLogger::RenderProcessExited "
      "ShellCloser::RenderProcessHostDestroyed "
      "ObserverLogger::RenderProcessHostDestroyed ",
      logging_string);
}

IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, KillProcessOnBadMojoMessage) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();

  host_destructions_ = 0;
  process_exits_ = 0;

  mojo::Remote<mojom::TestService> service;
  rph->BindReceiver(service.BindNewPipeAndPassReceiver());

  base::RunLoop run_loop;
  SetProcessExitCallback(rph, run_loop.QuitClosure());

  // Should reply with a bad message and cause process death.
  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(rph);
    service->DoSomething(base::DoNothing());
    run_loop.Run();
  }

  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

// Observes a WebContents and a specific frame within it, and waits until they
// both indicate that they are audible.
class AudioStartObserver : public WebContentsObserver {
 public:
  AudioStartObserver(WebContents* web_contents,
                     RenderFrameHost* render_frame_host,
                     base::OnceClosure audible_closure)
      : WebContentsObserver(web_contents),
        render_frame_host_(
            static_cast<RenderFrameHostImpl*>(render_frame_host)),
        contents_audible_(web_contents->IsCurrentlyAudible()),
        frame_audible_(render_frame_host_->HasMediaStreams(
            RenderFrameHostImpl::GetAudibleMediaStreamType())),
        audible_closure_(std::move(audible_closure)) {
    MaybeFireClosure();
  }
  ~AudioStartObserver() override = default;

  // WebContentsObserver:
  void OnAudioStateChanged(bool audible) override {
    DCHECK_NE(audible, contents_audible_);
    contents_audible_ = audible;
    MaybeFireClosure();
  }
  void OnFrameAudioStateChanged(RenderFrameHost* render_frame_host,
                                bool audible) override {
    if (render_frame_host_ != render_frame_host)
      return;
    DCHECK_NE(frame_audible_, audible);
    frame_audible_ = audible;
    MaybeFireClosure();
  }

 private:
  void MaybeFireClosure() {
    if (contents_audible_ && frame_audible_)
      std::move(audible_closure_).Run();
  }

  raw_ptr<RenderFrameHostImpl> render_frame_host_ = nullptr;
  bool contents_audible_ = false;
  bool frame_audible_ = false;
  base::OnceClosure audible_closure_;
};

// Tests that audio stream counts (used for process priority calculations) are
// properly set and cleared during media playback and renderer terminations.
//
// Note: This test can't run when the Mojo Renderer is used since it does not
// create audio streams through the normal audio pathways; at present this is
// only used by Chromecast.
//
// crbug.com/864476: flaky on Android for unclear reasons.
#if BUILDFLAG(ENABLE_MOJO_RENDERER) || BUILDFLAG(IS_ANDROID)
#define KillProcessZerosAudioStreams DISABLED_KillProcessZerosAudioStreams
#endif
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, KillProcessZerosAudioStreams) {
  // TODO(maxmorin): This test only uses an output stream. There should be a
  // similar test for input streams.
  embedded_test_server()->ServeFilesFromSourceDirectory(
      media::GetTestDataPath());
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/webaudio_oscillator.html")));
  RenderProcessHostImpl* rph = static_cast<RenderProcessHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());

  {
    // Start audio and wait for it to become audible, in both the frame *and*
    // the page.
    base::RunLoop run_loop;
    AudioStartObserver observer(shell()->web_contents(),
                                shell()->web_contents()->GetPrimaryMainFrame(),
                                run_loop.QuitClosure());

    EXPECT_EQ("OK", EvalJs(shell(), "StartOscillator();"))
        << "Failed to execute javascript.";
    run_loop.Run();

    // No point in running the rest of the test if this is wrong.
    ASSERT_EQ(1, rph->get_media_stream_count_for_testing());
  }

  host_destructions_ = 0;
  process_exits_ = 0;

  mojo::Remote<mojom::TestService> service;
  rph->BindReceiver(service.BindNewPipeAndPassReceiver());

  {
    // Force a bad message event to occur which will terminate the renderer.
    // Note: We post task the QuitClosure since RenderProcessExited() is called
    // before destroying BrowserMessageFilters; and the next portion of the test
    // must run after these notifications have been delivered.
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(rph);
    base::RunLoop run_loop;
    SetProcessExitCallback(rph, run_loop.QuitClosure());
    service->DoSomething(base::DoNothing());
    run_loop.Run();
  }

  {
    // Cycle UI and IO loop once to ensure OnChannelClosing() has been delivered
    // to audio stream owners and they get a chance to notify of stream closure.
    base::RunLoop run_loop;
    GetIOThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindPostTaskToCurrentDefault(run_loop.QuitClosure()));
    run_loop.Run();
  }

  // Verify shutdown went as expected.
  EXPECT_EQ(0, rph->get_media_stream_count_for_testing());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

// Test class instance to run specific setup steps for capture streams.
class CaptureStreamRenderProcessHostTest : public RenderProcessHostTestBase {
 public:
  void SetUp() override {
    // Pixel output is needed when digging pixel values out of video tags for
    // verification in VideoCaptureStream tests.
    EnablePixelOutput();
    RenderProcessHostTestBase::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // These flags are necessary to emulate camera input for getUserMedia()
    // tests.
    command_line->AppendSwitch(switches::kUseFakeUIForMediaStream);
    RenderProcessHostTestBase::SetUpCommandLine(command_line);
  }
};

// Tests that video capture stream count increments when getUserMedia() is
// called.
IN_PROC_BROWSER_TEST_F(CaptureStreamRenderProcessHostTest,
                       GetUserMediaIncrementsVideoCaptureStreams) {
  ASSERT_TRUE(embedded_test_server()->Start());
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/media/getusermedia.html")));
  RenderProcessHostImpl* rph = static_cast<RenderProcessHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());
  EXPECT_TRUE(ExecJs(shell(), "getUserMediaAndExpectSuccess({video: true});"))
      << "Failed to execute javascript.";
  EXPECT_EQ(1, rph->get_media_stream_count_for_testing());
}

// Tests that video capture stream count resets when getUserMedia() is called
// and stopped.
IN_PROC_BROWSER_TEST_F(CaptureStreamRenderProcessHostTest,
                       StopResetsVideoCaptureStreams) {
  ASSERT_TRUE(embedded_test_server()->Start());
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/media/getusermedia.html")));
  RenderProcessHostImpl* rph = static_cast<RenderProcessHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());
  EXPECT_TRUE(ExecJs(shell(), "getUserMediaAndStop({video: true});"))
      << "Failed to execute javascript.";
  EXPECT_EQ(0, rph->get_media_stream_count_for_testing());
}

// Tests that video capture stream counts (used for process priority
// calculations) are properly set and cleared during media playback and renderer
// terminations.
// Test is flaky on Android builders: https://crbug.com/352065578
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_KillProcessZerosVideoCaptureStreams \
  DISABLED_KillProcessZerosVideoCaptureStreams
#else
#define MAYBE_KillProcessZerosVideoCaptureStreams \
  KillProcessZerosVideoCaptureStreams
#endif
IN_PROC_BROWSER_TEST_F(CaptureStreamRenderProcessHostTest,
                       MAYBE_KillProcessZerosVideoCaptureStreams) {
  ASSERT_TRUE(embedded_test_server()->Start());
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/media/getusermedia.html")));
  RenderProcessHostImpl* rph = static_cast<RenderProcessHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());
  EXPECT_TRUE(ExecJs(shell(), "getUserMediaAndExpectSuccess({video: true});"))
      << "Failed to execute javascript.";
  EXPECT_EQ(1, rph->get_media_stream_count_for_testing());

  host_destructions_ = 0;
  process_exits_ = 0;

  mojo::Remote<mojom::TestService> service;
  rph->BindReceiver(service.BindNewPipeAndPassReceiver());

  {
    // Force a bad message event to occur which will terminate the renderer.
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(rph);
    base::RunLoop run_loop;
    SetProcessExitCallback(rph, run_loop.QuitClosure());
    service->DoSomething(base::DoNothing());
    run_loop.Run();
  }

  {
    // Cycle UI and IO loop once to ensure OnChannelClosing() has been delivered
    // to audio stream owners and they get a chance to notify of stream closure.
    base::RunLoop run_loop;
    GetIOThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindPostTaskToCurrentDefault(run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_EQ(0, rph->get_media_stream_count_for_testing());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

// Tests that media stream count increments when getUserMedia() is
// called with audio only.
IN_PROC_BROWSER_TEST_F(CaptureStreamRenderProcessHostTest,
                       GetUserMediaAudioOnlyIncrementsMediaStreams) {
  ASSERT_TRUE(embedded_test_server()->Start());
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/media/getusermedia.html")));
  RenderProcessHostImpl* rph = static_cast<RenderProcessHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());
  EXPECT_TRUE(ExecJs(
      shell(), "getUserMediaAndExpectSuccess({video: false, audio: true});"))
      << "Failed to execute javascript.";
  EXPECT_EQ(1, rph->get_media_stream_count_for_testing());
}

// Tests that media stream counts (used for process priority
// calculations) are properly set and cleared during media playback and renderer
// terminations for audio only streams.
IN_PROC_BROWSER_TEST_F(CaptureStreamRenderProcessHostTest,
                       KillProcessZerosAudioCaptureStreams) {
  ASSERT_TRUE(embedded_test_server()->Start());
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/media/getusermedia.html")));
  RenderProcessHostImpl* rph = static_cast<RenderProcessHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());
  EXPECT_TRUE(ExecJs(
      shell(), "getUserMediaAndExpectSuccess({video: false, audio: true});"))
      << "Failed to execute javascript.";
  EXPECT_EQ(1, rph->get_media_stream_count_for_testing());

  host_destructions_ = 0;
  process_exits_ = 0;

  mojo::Remote<mojom::TestService> service;
  rph->BindReceiver(service.BindNewPipeAndPassReceiver());

  {
    // Force a bad message event to occur which will terminate the renderer.
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(rph);
    base::RunLoop run_loop;
    SetProcessExitCallback(rph, run_loop.QuitClosure());
    service->DoSomething(base::DoNothing());
    run_loop.Run();
  }

  {
    // Cycle UI and IO loop once to ensure OnChannelClosing() has been delivered
    // to audio stream owners and they get a chance to notify of stream closure.
    base::RunLoop run_loop;
    GetIOThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindPostTaskToCurrentDefault(run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_EQ(0, rph->get_media_stream_count_for_testing());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, KeepAliveRendererProcess) {
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(HandleBeacon));
  ASSERT_TRUE(embedded_test_server()->Start());

  if (!AreAllSitesIsolatedForTesting()) {
    // Isolate "foo.com" so we are guaranteed that navigations to this site
    // will be in a different process.
    IsolateOriginsForTesting(embedded_test_server(), shell()->web_contents(),
                             {"foo.com"});
  }

  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/send-beacon.html")));

  RenderFrameHostImpl* rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderProcessHostImpl* rph =
      static_cast<RenderProcessHostImpl*>(rfh->GetProcess());

  // Disable the BackForwardCache to ensure the old process is going to be
  // released.
  DisableBackForwardCacheForTesting(shell()->web_contents(),
                                    BackForwardCache::TEST_REQUIRES_NO_CACHING);

  host_destructions_ = 0;
  process_exits_ = 0;
  Observe(rph);
  rfh->SetKeepAliveTimeoutForTesting(base::Seconds(30));

  if (IsKeepAliveInBrowserMigrationEnabled()) {
    // When fetch keepalive in browser migration is enabled, the process will be
    // able to exit immediately. Instead of verifying the time it takes until it
    // exits, verify that the `keep_alive_ref_count()` is as expected.
    EXPECT_EQ(rph->keep_alive_ref_count(), 0);
  }

  // Navigate to a site that will be in a different process.
  base::TimeTicks start = base::TimeTicks::Now();
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("foo.com", "/title1.html")));

  WaitUntilProcessExits(1);

  EXPECT_LT(base::TimeTicks::Now() - start, base::Seconds(30));
}

// TODO(crbug.com/40275040): Fix and re-enable.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       DISABLED_KeepAliveRendererProcessWithServiceWorker) {
  if (IsKeepAliveInBrowserMigrationEnabled()) {
    // TODO(crbug.com/40236167): Add keepalive in-browser support for workers.
    return;
  }

  base::RunLoop run_loop;
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(HandleHungBeacon, run_loop.QuitClosure()));
  ASSERT_TRUE(embedded_test_server()->Start());

  EXPECT_TRUE(NavigateToURL(
      shell(),
      embedded_test_server()->GetURL("/workers/service_worker_setup.html")));
  EXPECT_EQ("ok", EvalJs(shell(), "setup();"));

  RenderProcessHostImpl* rph = static_cast<RenderProcessHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());
  // 1 for the service worker.
  EXPECT_EQ(rph->worker_ref_count(), 1);
  EXPECT_EQ(rph->keep_alive_ref_count(), 0);

  // We use /workers/send-beacon.html, not send-beacon.html, due to the
  // service worker scope rule.
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/workers/send-beacon.html")));

  run_loop.Run();
  // We are still using the same process.
  ASSERT_EQ(shell()->web_contents()->GetPrimaryMainFrame()->GetProcess(), rph);
  // 1 for the service worker, 1 for the keepalive fetch.
  if (!IsKeepAliveInBrowserMigrationEnabled()) {
    EXPECT_EQ(rph->keep_alive_ref_count(), 1);
  } else {
    // When fetch keepalive in browser migration is enabled, the process will be
    // able to exit immediately.
    EXPECT_EQ(rph->keep_alive_ref_count(), 0);
  }
  EXPECT_EQ(rph->worker_ref_count(), 1);
}

// Test is flaky on Android builders: https://crbug.com/875179
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN)
#define MAYBE_KeepAliveRendererProcess_Hung \
  DISABLED_KeepAliveRendererProcess_Hung
#else
#define MAYBE_KeepAliveRendererProcess_Hung KeepAliveRendererProcess_Hung
#endif
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       MAYBE_KeepAliveRendererProcess_Hung) {
  // Disable HangWatcher so it doesn't interfere with this test when hangs take
  // place.
  base::HangWatcher::StopMonitoringForTesting();

  // The test assumes that the render process exits after 1 second. But this
  // will be prevented if the process still hosts a bfcached page. So disable
  // BFCache for this test.
  content::DisableBackForwardCacheForTesting(
      shell()->web_contents(),
      content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(HandleHungBeacon, base::RepeatingClosure()));
  ASSERT_TRUE(embedded_test_server()->Start());

  const auto kTestUrl = embedded_test_server()->GetURL("/send-beacon.html");
  if (IsIsolatedOriginRequiredToGuaranteeDedicatedProcess()) {
    // Isolate host so that the first and second navigation are guaranteed to
    // be in different processes.
    IsolateOriginsForTesting(embedded_test_server(), shell()->web_contents(),
                             {kTestUrl.GetHost()});
  }
  EXPECT_TRUE(NavigateToURL(shell(), kTestUrl));

  RenderFrameHostImpl* rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderProcessHostImpl* rph =
      static_cast<RenderProcessHostImpl*>(rfh->GetProcess());

  // Disable the BackForwardCache to ensure the old process is going to be
  // released.
  DisableBackForwardCacheForTesting(shell()->web_contents(),
                                    BackForwardCache::TEST_REQUIRES_NO_CACHING);
  host_destructions_ = 0;
  process_exits_ = 0;
  Observe(rph);
  rfh->SetKeepAliveTimeoutForTesting(base::Seconds(1));

  if (IsKeepAliveInBrowserMigrationEnabled()) {
    // When fetch keepalive in browser migration is enabled, the process will be
    // able to exit immediately. Instead of verifying the time it takes until it
    // exits, verify that the `keep_alive_ref_count()` is as expected.
    EXPECT_EQ(rph->keep_alive_ref_count(), 0);
  }

  base::TimeTicks start = base::TimeTicks::Now();
  EXPECT_TRUE(NavigateToURL(shell(), GURL("data:text/html,<p>hello</p>")));

  WaitUntilProcessExits(1);

  if (!IsKeepAliveInBrowserMigrationEnabled()) {
    EXPECT_GE(base::TimeTicks::Now() - start, base::Seconds(1));
  }
}

// Test is flaky on Android builders: https://crbug.com/875179
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_WIN)
#define MAYBE_FetchKeepAliveRendererProcess_Hung \
  DISABLED_FetchKeepAliveRendererProcess_Hung
#else
#define MAYBE_FetchKeepAliveRendererProcess_Hung \
  FetchKeepAliveRendererProcess_Hung
#endif
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       MAYBE_FetchKeepAliveRendererProcess_Hung) {
  // Disable HangWatcher so it doesn't interfere with this test when hangs take
  // place.
  base::HangWatcher::StopMonitoringForTesting();

  // The test assumes that the render process exits after 1 second. But this
  // will be prevented if the process still hosts a bfcached page. So disable
  // BFCache for this test.
  content::DisableBackForwardCacheForTesting(
      shell()->web_contents(),
      content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(HandleHungBeacon, base::RepeatingClosure()));
  ASSERT_TRUE(embedded_test_server()->Start());

  const auto kTestUrl = embedded_test_server()->GetURL("/fetch-keepalive.html");
  if (IsIsolatedOriginRequiredToGuaranteeDedicatedProcess()) {
    // Isolate host so that the first and second navigation are guaranteed to
    // be in different processes.
    IsolateOriginsForTesting(embedded_test_server(), shell()->web_contents(),
                             {kTestUrl.GetHost()});
  }

  EXPECT_TRUE(NavigateToURL(shell(), kTestUrl));

  RenderFrameHostImpl* rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderProcessHostImpl* rph =
      static_cast<RenderProcessHostImpl*>(rfh->GetProcess());

  // Disable the BackForwardCache to ensure the old process is going to be
  // released.
  DisableBackForwardCacheForTesting(shell()->web_contents(),
                                    BackForwardCache::TEST_REQUIRES_NO_CACHING);

  host_destructions_ = 0;
  process_exits_ = 0;
  Observe(rph);
  rfh->SetKeepAliveTimeoutForTesting(base::Seconds(1));

  if (IsKeepAliveInBrowserMigrationEnabled()) {
    // Wait for the page to make the keepalive request.
    const std::u16string waiting = u"Waiting";
    TitleWatcher watcher(shell()->web_contents(), waiting);
    ASSERT_EQ(waiting, watcher.WaitAndGetTitle());
    // When fetch keepalive in browser migration is enabled, the process will be
    // able to exit immediately. Instead of verifying the time it takes until it
    // exits, verify that the `keep_alive_ref_count()` is as expected.
    EXPECT_EQ(rph->keep_alive_ref_count(), 0);
  }

  base::TimeTicks start = base::TimeTicks::Now();
  EXPECT_TRUE(NavigateToURL(shell(), GURL("data:text/html,<p>hello</p>")));

  WaitUntilProcessExits(1);

  if (!IsKeepAliveInBrowserMigrationEnabled()) {
    EXPECT_GE(base::TimeTicks::Now() - start, base::Seconds(1));
  }
}

IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, ManyKeepaliveRequests) {
  auto resolver =
      base::MakeRefCounted<DelayedHttpResponseWithResolver::Resolver>();
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(HandleHungBeaconWithResolver, resolver));
  const std::u16string title = u"Resolved";
  const std::u16string waiting = u"Waiting";

  ASSERT_TRUE(embedded_test_server()->Start());
  EXPECT_TRUE(NavigateToURL(
      shell(),
      embedded_test_server()->GetURL("/fetch-keepalive.html?requests=256")));

  {
    // Wait for the page to make all the keepalive requests.
    TitleWatcher watcher(shell()->web_contents(), waiting);
    EXPECT_EQ(waiting, watcher.WaitAndGetTitle());
  }

  resolver->Resolve();

  {
    TitleWatcher watcher(shell()->web_contents(), title);
    EXPECT_EQ(title, watcher.WaitAndGetTitle());
  }
}

IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, TooManyKeepaliveRequests) {
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(HandleHungBeacon, base::RepeatingClosure()));
  ASSERT_TRUE(embedded_test_server()->Start());
  const std::u16string title = u"Rejected";

  TitleWatcher watcher(shell()->web_contents(), title);

  EXPECT_TRUE(NavigateToURL(
      shell(),
      embedded_test_server()->GetURL("/fetch-keepalive.html?requests=257")));

  EXPECT_EQ(title, watcher.WaitAndGetTitle());
}

// Records the value of |host->IsProcessBackgrounded()| when it changes.
// |host| must remain a valid reference for the lifetime of this object.
class IsProcessBackgroundedObserver : public RenderProcessHostInternalObserver {
 public:
  explicit IsProcessBackgroundedObserver(RenderProcessHostImpl* host) {
    host_observation_.Observe(host);
  }

  void RenderProcessPriorityChanged(RenderProcessHostImpl* host) override {
    priority_ = host->GetPriority();
  }

  // Returns the latest recorded value if there was one and resets the recorded
  // value to |nullopt|.
  std::optional<base::Process::Priority> TakeValue() {
    auto value = priority_;
    priority_ = std::nullopt;
    return value;
  }

 private:
  // Stores the last observed value of GetPriority() for a host.
  std::optional<base::Process::Priority> priority_;
  base::ScopedObservation<RenderProcessHostImpl,
                          RenderProcessHostInternalObserver>
      host_observation_{this};
};

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, PriorityOverride) {
  // Start up a real renderer process.
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  RenderProcessHostImpl* process = static_cast<RenderProcessHostImpl*>(rph);

  IsProcessBackgroundedObserver observer(process);

  // It starts off as normal priority with no override.
  EXPECT_FALSE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kUserBlocking);
  EXPECT_FALSE(observer.TakeValue().has_value());

  process->SetPriorityOverride(base::Process::Priority::kBestEffort);
  EXPECT_TRUE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kBestEffort);
  EXPECT_EQ(observer.TakeValue().value(), process->GetPriority());

  process->SetPriorityOverride(base::Process::Priority::kUserBlocking);
  EXPECT_TRUE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kUserBlocking);
  EXPECT_EQ(observer.TakeValue().value(), process->GetPriority());

  process->SetPriorityOverride(base::Process::Priority::kBestEffort);
  EXPECT_TRUE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kBestEffort);
  EXPECT_EQ(observer.TakeValue().value(), process->GetPriority());

  // Add a media stream, and expect the process to *stay* backgrounded.
  process->OnMediaStreamAdded();
  EXPECT_TRUE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kBestEffort);
  EXPECT_EQ(observer.TakeValue().value(), process->GetPriority());

  // TODO(pmonette): Pending views will be taken into account if
  // kPriorityOverridePendingViews is enabled.
  base::Process::Priority kExpectedPriorityPendingViews =
      base::FeatureList::IsEnabled(features::kPriorityOverridePendingViews)
          ? base::Process::Priority::kUserBlocking
          : base::Process::Priority::kBestEffort;

  process->AddPendingView();
  EXPECT_TRUE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetPriority(), kExpectedPriorityPendingViews);
  EXPECT_EQ(observer.TakeValue().value(), process->GetPriority());

  process->RemovePendingView();
  EXPECT_TRUE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kBestEffort);
  EXPECT_EQ(observer.TakeValue().value(), process->GetPriority());

  // Clear the override. The media stream should cause the process to go back to
  // being foregrounded.
  process->ClearPriorityOverride();
  EXPECT_FALSE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kUserBlocking);
  EXPECT_EQ(observer.TakeValue().value(), process->GetPriority());

  // Clear the media stream so the test doesn't explode.
  process->OnMediaStreamRemoved();
}
#endif  // !BUILDFLAG(IS_ANDROID)

struct BoostRenderProcessForLoadingBrowserTestParam {
  bool enable_boost_render_process_for_loading;
  std::string target_urls;
  bool renderer_initiated_navigation;
  bool expect_render_process_backgrounded;
  bool prioritize_restore;
  bool expect_render_process_backgrounded_on_restore;
};

// This test verifies `kBoostRenderProcessForLoading` feature can keep the
// RenderProcessHost foregrounded until `DOMContentLoaded` comes.
class BoostRenderProcessForLoadingBrowserTest
    : public RenderProcessHostTestBase,
      public WebContentsObserver,
      public ::testing::WithParamInterface<
          BoostRenderProcessForLoadingBrowserTestParam> {
 public:
  BoostRenderProcessForLoadingBrowserTest() {
    if (GetParam().enable_boost_render_process_for_loading) {
      feature_list_.InitWithFeaturesAndParameters(
          {{blink::features::kBoostRenderProcessForLoading,
            {{blink::features::kBoostRenderProcessForLoadingTargetUrls.name,
              GetParam().target_urls},
             {"prioritize_renderer_initiated", "false"},
             {blink::features::kBoostRenderProcessForLoadingPrioritizeRestore
                  .name,
              base::ToString(GetParam().prioritize_restore)}}}},
          {});
    } else {
      feature_list_.InitAndDisableFeature(
          blink::features::kBoostRenderProcessForLoading);
    }
  }

  WebContents& web_contents() { return *shell()->web_contents(); }

  void StartObservingDOMContentLoaded(WebContents& web_contents) {
    WebContentsObserver::Observe(&web_contents);
  }

 private:
  // Override WebContentsObserver.
  void DOMContentLoaded(RenderFrameHost* render_frame_host) override {
    RenderProcessHost* render_process_host = render_frame_host->GetProcess();
    // Emulate render_process_host is not visible to users.
    SetVisibleClients(render_process_host, 0);
    last_process_priority_on_domcontentloaded_ =
        render_process_host->GetPriority();
  }

 protected:
  std::optional<base::Process::Priority>
      last_process_priority_on_domcontentloaded_;
  base::test::ScopedFeatureList feature_list_;
};

const BoostRenderProcessForLoadingBrowserTestParam
    kBoostRenderProcessForLoadingBrowserTestParams[] = {
        {
            .enable_boost_render_process_for_loading = false,
            .target_urls = "[]",
            .renderer_initiated_navigation = false,
            .expect_render_process_backgrounded = true,
            .prioritize_restore = false,
            .expect_render_process_backgrounded_on_restore = true,
        },
        {
            .enable_boost_render_process_for_loading = true,
            .target_urls = "[]",
            .renderer_initiated_navigation = false,
            .expect_render_process_backgrounded = false,
            .prioritize_restore = false,
            .expect_render_process_backgrounded_on_restore = true,
        },
        {
            .enable_boost_render_process_for_loading = true,
            .target_urls = "[]",
            .renderer_initiated_navigation = false,
            .expect_render_process_backgrounded = false,
            .prioritize_restore = true,
            .expect_render_process_backgrounded_on_restore = false,
        },
        {
            .enable_boost_render_process_for_loading = true,
            .target_urls = "[]",
            .renderer_initiated_navigation = true,
            .expect_render_process_backgrounded = true,
            .prioritize_restore = false,
            .expect_render_process_backgrounded_on_restore = true,
        },
        {
            .enable_boost_render_process_for_loading = true,
            .target_urls = "[\"http://a.com/simple_page.html\", "
                           "\"http://b.com/simple_page.html\"]",
            .renderer_initiated_navigation = false,
            .expect_render_process_backgrounded = false,
            .prioritize_restore = false,
            .expect_render_process_backgrounded_on_restore = true,
        },
        {
            .enable_boost_render_process_for_loading = true,
            .target_urls = "[\"http://b.com/simple_page.html\", "
                           "\"http://c.com/simple_page.html\"]",
            .renderer_initiated_navigation = false,
            .expect_render_process_backgrounded = true,
            .prioritize_restore = false,
            .expect_render_process_backgrounded_on_restore = true,
        },
        {
            .enable_boost_render_process_for_loading = true,
            .target_urls = "[\"http://a.co.jp/simple_page.html\"]",
            .renderer_initiated_navigation = false,
            .expect_render_process_backgrounded = false,
            .prioritize_restore = false,
            .expect_render_process_backgrounded_on_restore = true,
        },
};

INSTANTIATE_TEST_SUITE_P(
    All,
    BoostRenderProcessForLoadingBrowserTest,
    testing::ValuesIn(kBoostRenderProcessForLoadingBrowserTestParams));

IN_PROC_BROWSER_TEST_P(BoostRenderProcessForLoadingBrowserTest,
                       VerifyRenderProcessBackgrounded) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL empty_url(embedded_test_server()->GetURL("a.com", "/empty.html"));
  GURL test_url(embedded_test_server()->GetURL("a.com", "/simple_page.html"));

  EXPECT_TRUE(NavigateToURL(shell(), empty_url));

  {
    StartObservingDOMContentLoaded(web_contents());
    if (GetParam().renderer_initiated_navigation) {
      EXPECT_TRUE(ExecJs(shell(), JsReplace("location = $1", test_url)));
      EXPECT_TRUE(WaitForLoadStop(&web_contents()));
    } else {
      EXPECT_TRUE(NavigateToURL(shell(), test_url));
    }
    EXPECT_EQ(*last_process_priority_on_domcontentloaded_,
              GetParam().expect_render_process_backgrounded
                  ? base::Process::Priority::kBestEffort
                  : base::Process::Priority::kUserBlocking);

    // After DOMContentLoaded, the process priority becomes kBestEffort.
    EXPECT_EQ(web_contents().GetPrimaryMainFrame()->GetProcess()->GetPriority(),
              base::Process::Priority::kBestEffort);
  }

  {
    // Clone the tab and restore the page.
    std::unique_ptr<WebContents> new_tab = web_contents().Clone();
    StartObservingDOMContentLoaded(*new_tab);
    TestNavigationObserver clone_observer(new_tab.get());
    NavigationHandleCommitObserver observer(new_tab.get(), test_url);
    new_tab->GetController().LoadIfNecessary();
    clone_observer.Wait();
    EXPECT_EQ(observer.navigation_type(),
              blink::mojom::NavigationType::RESTORE);
    EXPECT_EQ(*last_process_priority_on_domcontentloaded_,
              GetParam().expect_render_process_backgrounded_on_restore
                  ? base::Process::Priority::kBestEffort
                  : base::Process::Priority::kUserBlocking);

    // After DOMContentLoaded, the process priority becomes kBestEffort.
    EXPECT_EQ(new_tab->GetPrimaryMainFrame()->GetProcess()->GetPriority(),
              base::Process::Priority::kBestEffort);
  }
}

// This test verifies properties of RenderProcessHostImpl *before* Init method
// is called.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, ConstructedButNotInitializedYet) {
  RenderProcessHost* process =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          ShellContentBrowserClient::Get()->browser_context(), nullptr);

  // Just verifying that the arguments of CreateRenderProcessHostForTesting got
  // processed correctly.
  EXPECT_EQ(ShellContentBrowserClient::Get()->browser_context(),
            process->GetBrowserContext());
  EXPECT_FALSE(process->IsForGuestsOnly());

  // There should be no OS process before Init() method is called.
  EXPECT_FALSE(process->IsInitializedAndNotDead());
  EXPECT_FALSE(process->IsReady());
  EXPECT_FALSE(process->GetProcess().IsValid());
  EXPECT_EQ(base::kNullProcessHandle, process->GetProcess().Handle());

  // TODO(lukasza): https://crbug.com/813045: RenderProcessHost shouldn't have
  // an associated IPC channel (and shouldn't accumulate IPC messages) unless
  // the Init() method was called and the RPH either has connection to an actual
  // OS process or is currently attempting to spawn the OS process.  After this
  // bug is fixed the 1st test assertion below should be reversed (unsure about
  // the 2nd one).
  EXPECT_TRUE(process->GetChannel());
  EXPECT_TRUE(process->GetRendererInterface());

  // Cleanup the resources acquired by the test.
  process->Cleanup();
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
// Hosts that are never launched (e.g. for tabs restored in the background)
// shouldn't hold file descriptors for shared memory regions, otherwise
// restoring a large session can exhaust RLIMIT_NOFILE. See
// https://crbug.com/456521731.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       ConstructedButNotInitializedHoldsNoSharedMemoryFds) {
  constexpr int kNumHosts = 50;
  std::unique_ptr<base::ProcessMetrics> metrics =
      base::ProcessMetrics::CreateCurrentProcessMetrics();
  const int fd_count_before = metrics->GetOpenFdCount();
  ASSERT_GE(fd_count_before, 0);

  std::vector<RenderProcessHost*> processes;
  for (int i = 0; i < kNumHosts; ++i) {
    processes.push_back(
        RenderProcessHostImpl::CreateRenderProcessHostForTesting(
            ShellContentBrowserClient::Get()->browser_context(), nullptr));
  }
  const int fd_count_after = metrics->GetOpenFdCount();

  // Allow some slack for file descriptors opened concurrently by other
  // threads; each unlaunched host used to hold at least one.
  EXPECT_LT(fd_count_after - fd_count_before, kNumHosts / 2);

  for (RenderProcessHost* process : processes) {
    process->Cleanup();
  }
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
// This test verifies that the process priority can be correctly set before
// initializing the RenderProcessHost after introducing
// MaybeUpdateSpareRendererPriorityOnReady.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       SetSpareRendererPriorityBeforeInitialization) {
  using ChildBindingState = base::android::ChildBindingState;
  RenderProcessHostImpl* process = static_cast<RenderProcessHostImpl*>(
      RenderProcessHostImpl::CreateSpareRenderProcessHost(
          ShellContentBrowserClient::Get()->browser_context(), nullptr));

  // Before Init(), the priority is not updated yet.
  EXPECT_TRUE(process->HasSpareRendererPriority());
  EXPECT_EQ(process->GetEffectiveImportance(), ChildProcessImportance::NORMAL);
  EXPECT_EQ(process->GetEffectiveChildBindingState(),
            ChildBindingState::UNBOUND);

  RenderProcessHostWatcher watcher(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
  process->Init();
  watcher.Wait();

  EXPECT_TRUE(process->HasSpareRendererPriority());
  process->Cleanup();
}

IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, PriorityOverrideAndroid) {
  // Start up a real renderer process.
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  auto* web_contents = shell()->web_contents();
  RenderProcessHostImpl* process = static_cast<RenderProcessHostImpl*>(
      web_contents->GetPrimaryMainFrame()->GetProcess());
  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  EXPECT_FALSE(process->HasPriorityOverride());

  // === Case 1: Tab is Active/Visible (Client Importance is IMPORTANT) ===
  web_contents->SetPrimaryPageImportance(ChildProcessImportance::IMPORTANT,
                                         ChildProcessImportance::NORMAL);

  // Applying an override lower than the client importance should NOT downgrade
  // it.
  process->SetPriorityOverride(base::Process::Priority::kBestEffort);
  EXPECT_TRUE(process->HasPriorityOverride());

  // Importance and bindings must remain at the maximum level.
  EXPECT_EQ(process->GetEffectiveImportance(),
            ChildProcessImportance::IMPORTANT);

  // === Case 2: Simulate tab is Hidden (Client Importance drops to NORMAL) ===
  web_contents->SetPrimaryPageImportance(ChildProcessImportance::NORMAL,
                                         ChildProcessImportance::NORMAL);

  // The client importance drops and our priority override is still
  // kBestEffort. The effective importance should now fall to NORMAL (WAIVED)
  // since both inputs are NORMAL.
  EXPECT_EQ(process->GetEffectiveImportance(), ChildProcessImportance::NORMAL);

  // Upgrade to base::Process::Priority::kUserVisible (corresponds to MODERATE).
  process->SetPriorityOverride(base::Process::Priority::kUserVisible);
  EXPECT_EQ(process->GetEffectiveImportance(),
            ChildProcessImportance::MODERATE);

  // Upgrade to base::Process::Priority::kUserBlocking (corresponds to
  // IMPORTANT).
  process->SetPriorityOverride(base::Process::Priority::kUserBlocking);
  EXPECT_EQ(process->GetEffectiveImportance(),
            ChildProcessImportance::IMPORTANT);

  // Clear override.
  process->ClearPriorityOverride();
  EXPECT_FALSE(process->HasPriorityOverride());
  EXPECT_EQ(process->GetEffectiveImportance(), ChildProcessImportance::NORMAL);
}
#endif

// Observer that listens for process exits and counts when they are treated as
// fast shutdown cases.
class FastShutdownExitObserver : public RenderProcessHostObserver {
 public:
  explicit FastShutdownExitObserver(RenderProcessHost* process) {
    observation_.Observe(process);
  }
  ~FastShutdownExitObserver() override = default;

  // RenderProcessHostObserver:
  void RenderProcessExited(RenderProcessHost* host,
                           const ChildProcessTerminationInfo& info) override {
    if (host->FastShutdownStarted()) {
      fast_shutdown_exit_count_++;
    }
  }

  void RenderProcessHostDestroyed(RenderProcessHost* host) override {
    observation_.Reset();
  }

  int fast_shutdown_exit_count() { return fast_shutdown_exit_count_; }

  void reset_exit_count() { fast_shutdown_exit_count_ = 0; }

 private:
  base::ScopedObservation<RenderProcessHost, RenderProcessHostObserver>
      observation_{this};
  int fast_shutdown_exit_count_ = 0;
};

class DiscardFrameBrowserTest : public RenderProcessHostTestBase,
                                public WebContentsObserver {
 public:
  void SetUp() override {
    feature_list_.InitAndEnableFeature(features::kWebContentsDiscard);
    RenderProcessHostTestBase::SetUp();
  }

  void SetUpOnMainThread() override {
    WebContentsObserver::Observe(shell()->web_contents());
    RenderProcessHostTestBase::SetUpOnMainThread();
  }

  WebContents& web_contents() { return *shell()->web_contents(); }

  // WebContentsObserver implementation
  void AboutToBeDiscarded(WebContents* web_contents) override {
    RenderProcessHost* process =
        web_contents->GetPrimaryMainFrame()->GetProcess();
    priority_at_about_to_be_discarded_ = process->GetPriority();
  }

  void WasDiscarded() override {
    RenderProcessHost* process =
        web_contents().GetPrimaryMainFrame()->GetProcess();
    priority_at_was_discarded_ = process->GetPriority();
  }

 protected:
  std::optional<base::Process::Priority> priority_at_about_to_be_discarded_;
  std::optional<base::Process::Priority> priority_at_was_discarded_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(DiscardFrameBrowserTest,
                       VerifyRenderProcessPriorityBoostedOnDiscard) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url(embedded_test_server()->GetURL("a.com", "/simple_page.html"));
  EXPECT_TRUE(NavigateToURL(shell(), test_url));

  // Put the tab in the background.
  web_contents().WasHidden();
  RenderProcessHost* process =
      web_contents().GetPrimaryMainFrame()->GetProcess();
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kBestEffort);

  // Keep the renderer process alive after discard.
  EXPECT_TRUE(process->IsInitializedAndNotDead());
  process->IncrementPendingReuseRefCount();

  // Discard the page.
  web_contents().Discard(base::NullCallback());

  ASSERT_TRUE(priority_at_about_to_be_discarded_.has_value());
  EXPECT_EQ(*priority_at_about_to_be_discarded_,
            base::Process::Priority::kBestEffort);

  ASSERT_TRUE(priority_at_was_discarded_.has_value());
  EXPECT_EQ(*priority_at_was_discarded_,
            base::Process::Priority::kUserBlocking);

  // Now, wait for the discard to complete in the renderer and priority to drop.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return process->GetPriority() == base::Process::Priority::kBestEffort;
  }));
  EXPECT_EQ(process->GetPriority(), base::Process::Priority::kBestEffort);

  process->DecrementPendingReuseRefCount();
}

IN_PROC_BROWSER_TEST_F(DiscardFrameBrowserTest, VerifyFastShutdownWithWorker) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url(embedded_test_server()->GetURL("a.com", "/simple_page.html"));
  EXPECT_TRUE(NavigateToURL(shell(), test_url));

  RenderProcessHost* process =
      web_contents().GetPrimaryMainFrame()->GetProcess();

  // Add a worker to the process.
  EXPECT_TRUE(process->IsInitializedAndNotDead());
  process->IncrementWorkerRefCount();

  FastShutdownExitObserver fast_shutdown_observer(process);
  RenderProcessHostWatcher watcher(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  // Discard the page and verify that Stage 2 (the LocalMainFrame::Discard()
  // reply callback) initiates fast shutdown synchronously before running the
  // discard completion callback, rather than waiting ~500ms for
  // DiscardedRFHProcessHelper.
  base::RunLoop run_loop;
  web_contents().Discard(run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_TRUE(process->FastShutdownStarted());
  watcher.Wait();

  EXPECT_EQ(1, fast_shutdown_observer.fast_shutdown_exit_count());
  EXPECT_FALSE(process->IsInitializedAndNotDead());

  process->DecrementWorkerRefCount();
}

// This test verifies that a fast shutdown is possible for a starting process.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, FastShutdownForStartingProcess) {
  RenderProcessHost* process =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          ShellContentBrowserClient::Get()->browser_context(), nullptr);
  process->Init();
  EXPECT_TRUE(process->FastShutdownIfPossible());
  process->Cleanup();
}

// Verifies that a fast shutdown is possible with pending keepalive request.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       FastShutdownWithKeepAliveRequest) {
  base::RunLoop request_sent_loop, request_handled_loop;
  KeepAliveHandleContentBrowserClient browser_client(
      request_handled_loop.QuitClosure());
  embedded_test_server()->RegisterRequestHandler(
      base::BindRepeating(HandleHungBeacon, request_sent_loop.QuitClosure()));
  ASSERT_TRUE(embedded_test_server()->Start());

  const auto kTestUrl = embedded_test_server()->GetURL("/send-beacon.html");
  ASSERT_TRUE(NavigateToURL(shell(), kTestUrl));
  RenderFrameHostImpl* rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderProcessHostImpl* rph =
      static_cast<RenderProcessHostImpl*>(rfh->GetProcess());
  // Ensure keepalive request is sent.
  request_sent_loop.Run();

  if (IsKeepAliveInBrowserMigrationEnabled()) {
    // When fetch keepalive in browser migration is enabled, the process will be
    // able to exit immediately. Verify that the `keep_alive_ref_count()` is as
    // expected.
    EXPECT_EQ(rph->keep_alive_ref_count(), 0);
    EXPECT_TRUE(rph->FastShutdownIfPossible());
  } else {
    request_handled_loop.Run();
    EXPECT_EQ(rph->keep_alive_ref_count(), 1);
    EXPECT_FALSE(rph->FastShutdownIfPossible());
  }
}

// Tests that all RenderFrameHosts that lives in the process are accessible via
// RenderProcessHost::ForEachRenderFrameHost(), except those RenderFrameHosts
// whose lifecycle states are kSpeculative.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, ForEachRenderFrameHost) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url_a = embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a(a,a))");
  GURL url_b = embedded_test_server()->GetURL("b.com", "/title1.html");
  GURL url_new_window = embedded_test_server()->GetURL(
      "c.com", "/cross_site_iframe_factory.html?c(a)");
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  // 1. Navigate to `url_a`; it creates 4 RenderFrameHosts that live in the
  // same process.
  ASSERT_TRUE(NavigateToURL(shell(), url_a));
  RenderFrameHost* rfh_a = shell()->web_contents()->GetPrimaryMainFrame();
  std::vector<RenderFrameHost*> process_a_frames =
      CollectAllRenderFrameHosts(rfh_a);

  // 2. Open a new window, and navigate to a page with an a.com subframe.
  // The new subframe should reuse the same a.com process.
  Shell* new_window = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(new_window, url_new_window));
  auto* new_window_main_frame = static_cast<RenderFrameHostImpl*>(
      new_window->web_contents()->GetPrimaryMainFrame());
  ASSERT_EQ(new_window_main_frame->child_count(), 1u);
  RenderFrameHost* new_window_sub_frame =
      new_window_main_frame->child_at(0)->current_frame_host();
  ASSERT_EQ(rfh_a->GetProcess(), new_window_sub_frame->GetProcess());
  process_a_frames.push_back(new_window_sub_frame);

  // 3. Start to navigate to a cross-origin site, and hold the navigation
  // request. This behavior will create a speculative RenderFrameHost.
  WebContentsImpl* web_contents =
      static_cast<WebContentsImpl*>(shell()->web_contents());
  TestNavigationManager manager(web_contents, url_b);
  shell()->LoadURL(url_b);
  manager.WaitForSpeculativeRenderFrameHostCreation();

  // 4. Get the speculative RenderFrameHost.
  FrameTreeNode* root = web_contents->GetPrimaryFrameTree().root();
  RenderFrameHostImpl* rfh_b = root->render_manager()->speculative_frame_host();
  ASSERT_TRUE(rfh_b);
  EXPECT_EQ(RenderFrameHostLifecycleStateImpl::kSpeculative,
            rfh_b->lifecycle_state());

  std::vector<RenderFrameHost*> same_process_rfhs;
  auto non_speculative_rfh_collector =
      [&same_process_rfhs](RenderFrameHost* rfh) {
        auto* rfhi = static_cast<RenderFrameHostImpl*>(rfh);
        EXPECT_NE(RenderFrameHostLifecycleStateImpl::kSpeculative,
                  rfhi->lifecycle_state());
        same_process_rfhs.push_back(rfh);
      };

  // 5. Check all of the a.com RenderFrameHosts are tracked by `rph_a`.
  RenderProcessHostImpl* rph_a =
      static_cast<RenderProcessHostImpl*>(rfh_a->GetProcess());
  rph_a->ForEachRenderFrameHost(non_speculative_rfh_collector);
  EXPECT_EQ(5, rph_a->GetRenderFrameHostCount());
  EXPECT_EQ(5u, same_process_rfhs.size());
  EXPECT_THAT(same_process_rfhs,
              testing::UnorderedElementsAreArray(process_a_frames.data(),
                                                 process_a_frames.size()));

  // 6. Check the speculative RenderFrameHost is ignored.
  same_process_rfhs.clear();
  RenderProcessHostImpl* rph_b =
      static_cast<RenderProcessHostImpl*>(rfh_b->GetProcess());
  ASSERT_NE(rph_a, rph_b);
  rph_b->ForEachRenderFrameHost(non_speculative_rfh_collector);
  EXPECT_EQ(1, rph_b->GetRenderFrameHostCount());
  // The speculative RenderFrameHost should be filtered out.
  EXPECT_EQ(same_process_rfhs.size(), 0u);

  // 7. Resume the blocked navigation.
  ASSERT_TRUE(manager.WaitForNavigationFinished());

  // 8. Check that `RenderProcessHost::ForEachRenderFrameHost` does not filter
  // `rfh_b` out, because its lifecycle has changed to kActive.
  EXPECT_EQ(RenderFrameHostLifecycleStateImpl::kActive,
            rfh_b->lifecycle_state());

  EXPECT_EQ(1, rph_b->GetRenderFrameHostCount());
  same_process_rfhs.clear();
  rph_b->ForEachRenderFrameHost(non_speculative_rfh_collector);
  EXPECT_EQ(1, rph_b->GetRenderFrameHostCount());
  EXPECT_EQ(1u, same_process_rfhs.size());
  EXPECT_THAT(same_process_rfhs, testing::ElementsAre(rfh_b));
}

namespace {

// Observer that listens for process leak cleanup events. Note that this only
// hears about cases where the affected RenderViewHost is for the primary main
// frame.
class LeakCleanupObserver : public WebContentsObserver {
 public:
  explicit LeakCleanupObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}
  ~LeakCleanupObserver() override = default;

  // WebContentsObserver:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    termination_count_++;
    CHECK_EQ(status,
             base::TerminationStatus::TERMINATION_STATUS_NORMAL_TERMINATION);
  }

  int termination_count() { return termination_count_; }

  void reset_termination_count() { termination_count_ = 0; }

 private:
  int termination_count_ = 0;
};


}  // namespace

// Ensure that we don't leak a renderer process if there are only non-live
// RenderFrameHosts assigned to its RenderProcessHost (e.g., when the last live
// frame goes away). See https://crbug.com/1226834.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, AllowUnusedProcessToExit) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Ensure all sites get dedicated processes during the test.
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  // Set max renderers to 1 to force reusing a renderer process between two
  // unrelated tabs.
  RenderProcessHost::SetMaxRendererProcessCount(1);

  // The test assumes that the render process exits after navigation, but this
  // will be prevented if the process still hosts a bfcached page. Disable
  // BFCache for this test.
  content::DisableBackForwardCacheForTesting(
      shell()->web_contents(),
      content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  // Ensure the initial tab has not loaded yet.
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  RenderFrameHostImpl* original_rfh = root->current_frame_host();
  RenderProcessHost* original_process = original_rfh->GetProcess();
  ChildProcessId original_process_id = original_process->GetID();
  EXPECT_FALSE(original_process->IsInitializedAndNotDead());
  EXPECT_FALSE(original_rfh->IsRenderFrameLive());

  // Reset the process exit related counts and listen to process exit events.
  process_exits_ = 0;
  host_destructions_ = 0;
  Observe(original_process);
  FastShutdownExitObserver fast_shutdown_observer(original_process);

  // Create a second tab to a real URL. This will share the first
  // RenderProcessHost due to the low limit, and because it was not used or
  // locked.
  GURL url_a(embedded_test_server()->GetURL("a.com", "/title1.html"));
  Shell* shell2 =
      Shell::CreateNewWindow(shell()->web_contents()->GetBrowserContext(),
                             url_a, nullptr, gfx::Size());
  FrameTreeNode* root2 = static_cast<WebContentsImpl*>(shell2->web_contents())
                             ->GetPrimaryFrameTree()
                             .root();
  RenderFrameHostImpl* rfh2 = root2->current_frame_host();
  EXPECT_EQ(original_process, rfh2->GetProcess());
  EXPECT_TRUE(original_process->IsInitializedAndNotDead());
  EXPECT_TRUE(rfh2->IsRenderFrameLive());

  // The original RFH is still in an unloaded state.
  EXPECT_FALSE(original_rfh->IsRenderFrameLive());

  // Close shell2. This used to leave the process running, since original_rfh
  // was still counted as an active frame in the RenderProcessHost even though
  // it wasn't live.
  LeakCleanupObserver leak_cleanup_observer(shell()->web_contents());
  RenderProcessHostWatcher exit_observer(
      original_process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  RenderFrameDeletedObserver rfh2_deleted_observer(rfh2);
  shell2->Close();
  rfh2_deleted_observer.WaitUntilDeleted();
  exit_observer.Wait();
  EXPECT_TRUE(exit_observer.did_exit_normally());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
  EXPECT_EQ(1, leak_cleanup_observer.termination_count());

  // This cleanup should be considered similar to fast shutdown, for observers
  // that treat that case as expected behavior.
  EXPECT_EQ(1, fast_shutdown_observer.fast_shutdown_exit_count());

  EXPECT_EQ(original_rfh, root->current_frame_host());
  EXPECT_EQ(original_process, original_rfh->GetProcess());
  EXPECT_FALSE(original_process->IsInitializedAndNotDead());
  EXPECT_FALSE(original_rfh->IsRenderFrameLive());

  // There shouldn't be live RenderViewHosts or proxies either.
  EXPECT_FALSE(original_rfh->render_view_host()->IsRenderViewLive());
  EXPECT_FALSE(
      root->current_frame_host()
          ->browsing_context_state()
          ->GetRenderFrameProxyHost(original_rfh->GetSiteInstance()->group()));

  // Reset the process exit related counts.
  process_exits_ = 0;
  host_destructions_ = 0;
  leak_cleanup_observer.reset_termination_count();
  fast_shutdown_observer.reset_exit_count();

  // After the leak cleanup, navigate the original frame to the same site to
  // make sure it still works in the original RenderProcessHost, even though it
  // swaps to a new RenderFrameHost.
  EXPECT_TRUE(NavigateToURL(shell(), url_a));
  RenderFrameHostImpl* replaced_rfh = root->current_frame_host();
  ASSERT_EQ(original_process, replaced_rfh->GetProcess());
  EXPECT_EQ(original_process_id, replaced_rfh->GetProcess()->GetID());
  EXPECT_TRUE(replaced_rfh->GetProcess()->IsInitializedAndNotDead());
  EXPECT_TRUE(replaced_rfh->IsRenderFrameLive());
  EXPECT_FALSE(original_process->FastShutdownStarted());
  EXPECT_EQ(0, process_exits_);
  EXPECT_EQ(0, host_destructions_);
  EXPECT_EQ(0, fast_shutdown_observer.fast_shutdown_exit_count());
  EXPECT_EQ(0, leak_cleanup_observer.termination_count());

  // Ensure that the leak cleanup does not occur after a normal cross-process
  // navigation, since normal process cleanup generates different events,
  // including the full destruction of the RenderProcessHost.
  GURL url_b(embedded_test_server()->GetURL("b.com", "/title1.html"));
  RenderProcessHostWatcher cleanup_observer(
      original_process, RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  EXPECT_TRUE(NavigateToURL(shell(), url_b));
  cleanup_observer.Wait();
  RenderFrameHostImpl* rfh_b = root->current_frame_host();
  EXPECT_NE(original_process_id, rfh_b->GetProcess()->GetID());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(1, host_destructions_);

  // During the cross-process navigation, we should not have used the leak
  // cleanup approach. The leak cleanup would set FastShutdownStarted.
  EXPECT_EQ(0, fast_shutdown_observer.fast_shutdown_exit_count());
  EXPECT_EQ(0, leak_cleanup_observer.termination_count());
}

// Similar to AllowUnusedProcessToExit, for the case that a sad frame from a
// previous renderer crash is the only remaining RenderFrameHost in a process.
// See https://crbug.com/1226834.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       AllowUnusedProcessToExitAfterCrash) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Ensure all sites get dedicated processes during the test.
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  GURL initial_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b,b)"));
  EXPECT_TRUE(NavigateToURL(shell(), initial_url));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  RenderFrameHostImpl* child_rfh0 = root->child_at(0)->current_frame_host();
  RenderFrameHostImpl* child_rfh1 = root->child_at(1)->current_frame_host();
  RenderViewHostImpl* rvh_b = child_rfh0->render_view_host();
  ChildProcessId process_b_id = child_rfh0->GetProcess()->GetID();
  EXPECT_EQ(child_rfh0->GetProcess(), child_rfh1->GetProcess());
  EXPECT_TRUE(child_rfh0->GetProcess()->IsInitializedAndNotDead());
  EXPECT_TRUE(child_rfh0->IsRenderFrameLive());
  EXPECT_TRUE(child_rfh1->IsRenderFrameLive());
  EXPECT_TRUE(rvh_b->IsRenderViewLive());

  // Reset the process exit related counts.
  process_exits_ = 0;
  host_destructions_ = 0;
  Observe(child_rfh0->GetProcess());

  // Terminate the subframe process.
  {
    RenderProcessHostWatcher termination_observer(
        child_rfh0->GetProcess(),
        RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    child_rfh0->GetProcess()->Shutdown(0);
    termination_observer.Wait();
  }
  EXPECT_FALSE(child_rfh0->GetProcess()->IsInitializedAndNotDead());
  EXPECT_FALSE(child_rfh0->IsRenderFrameLive());
  EXPECT_FALSE(child_rfh1->IsRenderFrameLive());
  EXPECT_FALSE(rvh_b->IsRenderViewLive());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);

  // Reset the process exit related counts.
  process_exits_ = 0;
  host_destructions_ = 0;

  // Reload the first frame but not the second. This will replace child_rfh0
  // with a new RFH in the same SiteInstance and process as before.
  {
    TestFrameNavigationObserver reload_observer(root->child_at(0));
    std::string reload_script(
        "var f = document.getElementById('child-0');"
        "f.src = f.src;");
    EXPECT_TRUE(ExecJs(root, reload_script));
    reload_observer.Wait();
  }
  RenderFrameHostImpl* new_child_rfh0 = root->child_at(0)->current_frame_host();
  EXPECT_EQ(child_rfh1->GetProcess(), new_child_rfh0->GetProcess());
  EXPECT_TRUE(new_child_rfh0->GetProcess()->IsInitializedAndNotDead());
  EXPECT_TRUE(new_child_rfh0->IsRenderFrameLive());
  EXPECT_FALSE(child_rfh1->IsRenderFrameLive());

  // Navigate the first frame to a different process. This again replaces
  // new_child_rfh0 with a new RFH, now in a different process.
  GURL url_c(embedded_test_server()->GetURL("c.com", "/title1.html"));
  RenderProcessHostWatcher exit_observer(
      child_rfh1->GetProcess(),
      RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  RenderFrameDeletedObserver rfh_deleted_observer(new_child_rfh0);
  TestFrameNavigationObserver navigation_observer(root->child_at(0));
  EXPECT_TRUE(NavigateToURLFromRenderer(root->child_at(0), url_c));
  navigation_observer.Wait();
  rfh_deleted_observer.WaitUntilDeleted();
  exit_observer.Wait();
  EXPECT_NE(child_rfh1->GetProcess(),
            root->child_at(0)->current_frame_host()->GetProcess());

  // This used to leave the b.com process running, since child_rfh1 was still
  // counted as an active frame in the RenderProcessHost even though it wasn't
  // live.
  EXPECT_FALSE(child_rfh1->GetProcess()->IsInitializedAndNotDead());
  EXPECT_FALSE(child_rfh1->IsRenderFrameLive());
  EXPECT_FALSE(rvh_b->IsRenderViewLive());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);

  // There shouldn't be live proxies either.
  RenderFrameProxyHost* proxy =
      root->current_frame_host()
          ->browsing_context_state()
          ->GetRenderFrameProxyHost(child_rfh1->GetSiteInstance()->group());
  EXPECT_FALSE(proxy->is_render_frame_proxy_live());

  // Reset the process exit related counts.
  process_exits_ = 0;
  host_destructions_ = 0;

  // After the leak cleanup, reload the second frame to make sure it still works
  // in the original RenderProcessHost, even though it swaps to a new
  // RenderFrameHost.
  {
    TestFrameNavigationObserver reload_observer(root->child_at(1));
    std::string reload_script(
        "var f = document.getElementById('child-1');"
        "f.src = f.src;");
    EXPECT_TRUE(ExecJs(root, reload_script));
    reload_observer.Wait();
  }
  RenderFrameHostImpl* new_child_rfh1 = root->child_at(1)->current_frame_host();
  EXPECT_EQ(process_b_id, new_child_rfh1->GetProcess()->GetID());
  EXPECT_TRUE(new_child_rfh1->GetProcess()->IsInitializedAndNotDead());
  EXPECT_TRUE(new_child_rfh1->IsRenderFrameLive());
  EXPECT_EQ(0, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

namespace {

// Releases a worker refcount on `process_` when a navigation finishes (e.g.,
// when `~NavigationRequest()` destroys `ServiceWorkerClient` during
// `FrameTreeNode::CancelNavigation()`), and records whether the process was
// still alive immediately afterward.
class WorkerRefReleasingNavigationObserver : public WebContentsObserver {
 public:
  WorkerRefReleasingNavigationObserver(WebContents* web_contents,
                                       RenderProcessHost* process)
      : WebContentsObserver(web_contents), process_(process) {}

  void DidFinishNavigation(NavigationHandle* navigation_handle) override {
    if (process_) {
      RenderProcessHost* process = std::exchange(process_, nullptr);
      process->DecrementWorkerRefCount();
      released_ = true;
      process_alive_after_release_ = process->IsInitializedAndNotDead();
    }
  }

  bool released() const { return released_; }
  bool process_alive_after_release() const {
    return process_alive_after_release_;
  }

 private:
  raw_ptr<RenderProcessHost> process_;
  bool released_ = false;
  bool process_alive_after_release_ = false;
};

}  // namespace

// Regression test for b/569408565: Ensure that dropping the last worker
// refcount during `FrameTreeNode::CancelNavigation()` while detaching a
// non-live subframe does not make `RenderProcessHostImpl::Cleanup()` run
// `FastShutdown()` -> `RenderProcessGone()` and destroy the `FrameTreeNode`
// mid-detach. The process must still exit after the detach completes.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       NoReentrantCleanupOnSubframeDetachWithWorkerRef) {
  ASSERT_TRUE(embedded_test_server()->Start());
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  GURL initial_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b,b)"));
  EXPECT_TRUE(NavigateToURL(shell(), initial_url));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  RenderFrameHostImpl* child_rfh0 = root->child_at(0)->current_frame_host();
  RenderFrameHostImpl* child_rfh1 = root->child_at(1)->current_frame_host();
  RenderProcessHost* process_b = child_rfh0->GetProcess();

  // Start a cross-site navigation in child-0 and pause it before commit while
  // `child_rfh0` is still live (so no early RFH swap occurs, and the
  // speculative RFH is in a different process so terminating `process_b` does
  // not cancel the navigation).
  GURL url_c(embedded_test_server()->GetURL("c.com", "/title1.html"));
  TestNavigationManager nav_manager(shell()->web_contents(), url_c);
  ASSERT_TRUE(ExecJs(
      root, JsReplace("document.getElementById('child-0').src = $1;", url_c)));
  ASSERT_TRUE(nav_manager.WaitForRequestStart());

  // Terminate the b.com subframe process while the navigation is in flight so
  // both subframes are non-live while `child_rfh0` remains current_frame_host()
  // with an active NavigationRequest.
  {
    RenderProcessHostWatcher termination_observer(
        process_b, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    process_b->Shutdown(0);
    termination_observer.Wait();
  }
  ASSERT_FALSE(child_rfh0->IsRenderFrameLive());
  ASSERT_FALSE(child_rfh1->IsRenderFrameLive());
  ASSERT_EQ(child_rfh0, root->child_at(0)->current_frame_host());
  ASSERT_TRUE(root->child_at(0)->navigation_request());

  // Relaunch `process_b` and hold a worker refcount on it, simulating a service
  // worker running in `process_b`.
  ASSERT_TRUE(process_b->Init());
  process_b->IncrementWorkerRefCount();
  ASSERT_TRUE(process_b->IsInitializedAndNotDead());

  // When child-0's navigation is cancelled during detach, drop the worker
  // refcount on `process_b`.
  WorkerRefReleasingNavigationObserver nav_observer(shell()->web_contents(),
                                                    process_b);
  RenderProcessHostWatcher exit_observer(
      process_b, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  EXPECT_TRUE(ExecJs(root, "document.getElementById('child-0').remove();"));
  exit_observer.Wait();
  EXPECT_FALSE(process_b->IsInitializedAndNotDead());

  // The process must not have been shut down synchronously while the subframe
  // was being detached; it should only exit after the detach completes.
  ASSERT_TRUE(nav_observer.released());
  EXPECT_TRUE(nav_observer.process_alive_after_release());
}

class PostFastShutdownForNonLiveRenderFrameHostsTest
    : public RenderProcessHostTestBase {
 public:
  PostFastShutdownForNonLiveRenderFrameHostsTest() {
    feature_list_.InitAndEnableFeature(
        kPostFastShutdownForNonLiveRenderFrameHosts);
  }

 protected:
  // Sets up a(b) with a non-live b.com RFH and a live `process_b` kept alive by
  // a worker refcount.
  void SetUpProcessWithOnlyNonLiveRenderFrameHost(
      FrameTreeNode** root,
      RenderFrameHostImpl** child_rfh,
      RenderProcessHost** process_b) {
    ASSERT_TRUE(embedded_test_server()->Start());
    IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

    GURL initial_url(embedded_test_server()->GetURL(
        "a.com", "/cross_site_iframe_factory.html?a(b)"));
    ASSERT_TRUE(NavigateToURL(shell(), initial_url));
    *root = static_cast<WebContentsImpl*>(shell()->web_contents())
                ->GetPrimaryFrameTree()
                .root();
    *child_rfh = (*root)->child_at(0)->current_frame_host();
    *process_b = (*child_rfh)->GetProcess();
    ASSERT_NE((*root)->current_frame_host()->GetProcess(), *process_b);

    {
      RenderProcessHostWatcher termination_observer(
          *process_b, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
      (*process_b)->Shutdown(0);
      termination_observer.Wait();
    }
    ASSERT_FALSE((*child_rfh)->IsRenderFrameLive());

    ASSERT_TRUE((*process_b)->Init());
    (*process_b)->IncrementWorkerRefCount();
    ASSERT_TRUE((*process_b)->IsInitializedAndNotDead());

    process_exits_ = 0;
    host_destructions_ = 0;
    Observe(*process_b);
  }

  void FlushUIThreadTasks() {
    base::RunLoop run_loop;
    GetUIThreadTaskRunner({})->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PostFastShutdownForNonLiveRenderFrameHostsTest,
                       DefersFastShutdownUntilPostedTask) {
  FrameTreeNode* root = nullptr;
  RenderFrameHostImpl* child_rfh = nullptr;
  RenderProcessHost* process_b = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpProcessWithOnlyNonLiveRenderFrameHost(
      &root, &child_rfh, &process_b));

  RenderProcessHostWatcher exit_observer(
      process_b, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);

  process_b->DecrementWorkerRefCount();
  EXPECT_TRUE(process_b->IsInitializedAndNotDead());
  EXPECT_FALSE(process_b->FastShutdownStarted());
  EXPECT_FALSE(process_b->IsDeletingSoon());
  EXPECT_EQ(0, process_exits_);

  exit_observer.Wait();
  EXPECT_TRUE(exit_observer.did_exit_normally());
  EXPECT_FALSE(process_b->IsInitializedAndNotDead());
  EXPECT_TRUE(process_b->FastShutdownStarted());
  EXPECT_FALSE(process_b->IsDeletingSoon());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

IN_PROC_BROWSER_TEST_F(PostFastShutdownForNonLiveRenderFrameHostsTest,
                       ReChecksRefCountBeforeFastShutdown) {
  FrameTreeNode* root = nullptr;
  RenderFrameHostImpl* child_rfh = nullptr;
  RenderProcessHost* process_b = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpProcessWithOnlyNonLiveRenderFrameHost(
      &root, &child_rfh, &process_b));

  process_b->DecrementWorkerRefCount();
  ASSERT_TRUE(process_b->IsInitializedAndNotDead());
  process_b->IncrementWorkerRefCount();

  FlushUIThreadTasks();
  EXPECT_TRUE(process_b->IsInitializedAndNotDead());
  EXPECT_FALSE(process_b->FastShutdownStarted());
  EXPECT_EQ(0, process_exits_);

  RenderProcessHostWatcher exit_observer(
      process_b, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  process_b->DecrementWorkerRefCount();
  EXPECT_TRUE(process_b->IsInitializedAndNotDead());
  exit_observer.Wait();
  EXPECT_TRUE(exit_observer.did_exit_normally());
  EXPECT_FALSE(process_b->IsInitializedAndNotDead());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

IN_PROC_BROWSER_TEST_F(PostFastShutdownForNonLiveRenderFrameHostsTest,
                       ReChecksLiveRenderFrameHostBeforeFastShutdown) {
  FrameTreeNode* root = nullptr;
  RenderFrameHostImpl* child_rfh = nullptr;
  RenderProcessHost* process_b = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpProcessWithOnlyNonLiveRenderFrameHost(
      &root, &child_rfh, &process_b));

  process_b->DecrementWorkerRefCount();
  ASSERT_TRUE(process_b->IsInitializedAndNotDead());

  std::unique_ptr<WebContents> new_contents = WebContents::Create(
      WebContents::CreateParams(shell()->web_contents()->GetBrowserContext(),
                                child_rfh->GetSiteInstance()));
  auto* new_contents_impl = static_cast<WebContentsImpl*>(new_contents.get());
  ASSERT_TRUE(new_contents_impl->GetPrimaryFrameTree()
                  .root()
                  ->render_manager()
                  ->InitializeMainRenderFrameForImmediateUse());
  RenderFrameHostImpl* new_rfh = new_contents_impl->GetPrimaryMainFrame();
  ASSERT_EQ(new_rfh->GetProcess(), process_b);
  ASSERT_TRUE(new_rfh->IsRenderFrameLive());

  FlushUIThreadTasks();
  EXPECT_TRUE(process_b->IsInitializedAndNotDead());
  EXPECT_FALSE(process_b->FastShutdownStarted());
  EXPECT_EQ(0, process_exits_);

  RenderProcessHostWatcher exit_observer(
      process_b, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  new_contents.reset();
  EXPECT_TRUE(process_b->IsInitializedAndNotDead());
  exit_observer.Wait();
  EXPECT_TRUE(exit_observer.did_exit_normally());
  EXPECT_FALSE(process_b->IsInitializedAndNotDead());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

IN_PROC_BROWSER_TEST_F(PostFastShutdownForNonLiveRenderFrameHostsTest,
                       ResetIPCClearsPendingFlagAcrossRespawn) {
  FrameTreeNode* root = nullptr;
  RenderFrameHostImpl* child_rfh = nullptr;
  RenderProcessHost* process_b = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpProcessWithOnlyNonLiveRenderFrameHost(
      &root, &child_rfh, &process_b));

  process_b->DecrementWorkerRefCount();
  ASSERT_TRUE(process_b->IsInitializedAndNotDead());
  // Trigger `ProcessDied()`/`ResetIPC()` synchronously while the posted task is
  // still queued, then respawn and verify the stale task is ignored.
  ASSERT_TRUE(process_b->FastShutdownIfPossible(
      /*page_count=*/0, /*skip_unload_handlers=*/true));
  ASSERT_FALSE(process_b->IsInitializedAndNotDead());
  ASSERT_EQ(1, process_exits_);

  process_exits_ = 0;
  ASSERT_TRUE(process_b->Init());
  ASSERT_TRUE(process_b->IsInitializedAndNotDead());
  FlushUIThreadTasks();
  EXPECT_TRUE(process_b->IsInitializedAndNotDead());
  EXPECT_EQ(0, process_exits_);

  RenderProcessHostWatcher exit_observer(
      process_b, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  process_b->IncrementWorkerRefCount();
  process_b->DecrementWorkerRefCount();
  EXPECT_TRUE(process_b->IsInitializedAndNotDead());
  exit_observer.Wait();
  EXPECT_TRUE(exit_observer.did_exit_normally());
  EXPECT_FALSE(process_b->IsInitializedAndNotDead());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
}

IN_PROC_BROWSER_TEST_F(PostFastShutdownForNonLiveRenderFrameHostsTest,
                       DisableRefCountsRunsFastShutdownSynchronously) {
  FrameTreeNode* root = nullptr;
  RenderFrameHostImpl* child_rfh = nullptr;
  RenderProcessHost* process_b = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpProcessWithOnlyNonLiveRenderFrameHost(
      &root, &child_rfh, &process_b));

  process_b->DecrementWorkerRefCount();
  ASSERT_TRUE(process_b->IsInitializedAndNotDead());

  process_b->DisableRefCounts();
  EXPECT_FALSE(process_b->IsInitializedAndNotDead());
  EXPECT_TRUE(process_b->FastShutdownStarted());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);

  FlushUIThreadTasks();
  EXPECT_EQ(1, process_exits_);
}

IN_PROC_BROWSER_TEST_F(PostFastShutdownForNonLiveRenderFrameHostsTest,
                       FullCleanupCancelsQueuedFastShutdown) {
  FrameTreeNode* root = nullptr;
  RenderFrameHostImpl* child_rfh = nullptr;
  RenderProcessHost* process_b = nullptr;
  ASSERT_NO_FATAL_FAILURE(SetUpProcessWithOnlyNonLiveRenderFrameHost(
      &root, &child_rfh, &process_b));

  process_b->DecrementWorkerRefCount();
  ASSERT_TRUE(process_b->IsInitializedAndNotDead());

  RenderProcessHostWatcher destroy_observer(
      process_b, RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  root->frame_tree().RemoveFrame(root->child_at(0));
  EXPECT_TRUE(process_b->IsDeletingSoon());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(1, host_destructions_);

  destroy_observer.Wait();
  FlushUIThreadTasks();
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(1, host_destructions_);
}

// Test that RenderProcessHostImpl::Cleanup can handle nested deletions of
// RenderFrameHost objects, when we might encounter a parent RFH that is tracked
// among the IPC listeners but is no longer discoverable via FromID, while
// handling the deletion of a subframe. One way this can occur is during bfcache
// eviction.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, HandleNestedFrameDeletion) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Ensure all sites get dedicated processes during the test.
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  // Navigate to a page with a same-process subframe.
  GURL url_a(embedded_test_server()->GetURL("a.com", "/page_with_iframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url_a));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  RenderFrameHostImpl* rfh_a = root->current_frame_host();
  RenderProcessHost* process_a = rfh_a->GetProcess();
  ChildProcessId process_a_id = process_a->GetID();
  Observe(process_a);

  // Navigate cross-process and evict process A from the back-forward cache.
  // This should not cause a crash when looking for non-live RenderFrameHosts.
  GURL url_b(embedded_test_server()->GetURL("b.com", "/title1.html"));
  RenderProcessHostWatcher cleanup_observer(
      process_a, RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  EXPECT_TRUE(NavigateToURL(shell(), url_b));
  shell()->web_contents()->GetController().GetBackForwardCache().Flush();
  cleanup_observer.Wait();
  RenderFrameHostImpl* rfh_b = root->current_frame_host();
  EXPECT_NE(process_a_id, rfh_b->GetProcess()->GetID());
  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(1, host_destructions_);
}

namespace {

// Observer that listens for RenderFrameDeleted and iterates over the remaining
// RenderFrameHosts in the process at the time. This catches a case where a
// parent RenderFrameHost might not be found via RenderFrameHost::FromID because
// of nested frame deletion, which used to cause a CHECK failure.
class RenderFrameDeletionObserver : public WebContentsObserver {
 public:
  explicit RenderFrameDeletionObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}
  ~RenderFrameDeletionObserver() override = default;

  // WebContentsObserver:
  void RenderFrameDeleted(RenderFrameHost* render_frame_host) override {
    render_frame_deleted_count_++;

    // Find all other RenderFrameHosts in the process, which should exclude the
    // one being deleted.
    std::vector<RenderFrameHost*> all_rfhs;
    RenderProcessHost* process = render_frame_host->GetProcess();
    process->ForEachRenderFrameHost(
        [&all_rfhs](RenderFrameHost* rfh) { all_rfhs.push_back(rfh); });

    // Update the cumulative count of other RenderFrameHosts in the process.
    render_frame_host_iterator_count_ += all_rfhs.size();
  }

  // Returns how many time RenderFrameDeleted was called.
  int render_frame_deleted_count() { return render_frame_deleted_count_; }

  // Returns a cumulative count of how many remaining RenderFrameHosts were
  // found in the process at the time of any RenderFrameDeleted calls.
  int render_frame_host_iterator_count() {
    return render_frame_host_iterator_count_;
  }

 private:
  int render_frame_deleted_count_ = 0;
  int render_frame_host_iterator_count_ = 0;
};

}  // namespace

// Test that RenderProcessHost::ForEachRenderFrameHost can handle nested
// deletions of RenderFrameHost objects, when we might encounter a parent RFH
// that is no longer discoverable via FromID, while handling the deletion of a
// subframe. One way this can occur is during bfcache eviction.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, ForEachFrameNestedFrameDeletion) {
  // This test specifically wants to test with BackForwardCache eviction, so
  // skip it if BackForwardCache is disabled.
  if (!IsBackForwardCacheEnabled())
    return;
  ASSERT_TRUE(embedded_test_server()->Start());

  // Ensure all sites get dedicated processes during the test.
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  // Navigate to a page with a same-process subframe.
  GURL url_a(embedded_test_server()->GetURL("a.com", "/page_with_iframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), url_a));
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  RenderFrameHostImpl* rfh_a = root->current_frame_host();
  RenderProcessHost* process_a = rfh_a->GetProcess();
  ChildProcessId process_a_id = process_a->GetID();

  // Listen for RenderFrameDeleted and count the other RenderFrameHosts in the
  // process at the time.
  RenderFrameDeletionObserver rfh_deletion_observer(shell()->web_contents());

  // Navigate cross-process and evict process A from the back-forward cache.
  // This should not cause a crash when iterating over RenderFrameHosts.
  GURL url_b(embedded_test_server()->GetURL("b.com", "/title1.html"));
  RenderProcessHostWatcher cleanup_observer(
      process_a, RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  EXPECT_TRUE(NavigateToURL(shell(), url_b));
  shell()->web_contents()->GetController().GetBackForwardCache().Flush();
  cleanup_observer.Wait();
  RenderFrameHostImpl* rfh_b = root->current_frame_host();
  EXPECT_NE(process_a_id, rfh_b->GetProcess()->GetID());

  // RenderFrameDeleted should have been called for both the main frame and
  // subframe in process A.
  EXPECT_EQ(2, rfh_deletion_observer.render_frame_deleted_count());

  // The subframe's RenderFrameDeleted happens after both the main frame and
  // subframe have become undiscoverable by FromID (i.e., removed from
  // g_routing_id_frame_map). The subframe isn't expected to be found during its
  // own RenderFrameDeleted (since it has been removed from
  // render_frame_host_id_set_), but the partially destructed main frame also
  // isn't found at that time when iterating over other frames in the process.
  EXPECT_EQ(0, rfh_deletion_observer.render_frame_host_iterator_count());
}

#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, ZeroExecutionTimes) {
  // This test only works if the renderer process is sandboxed.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          sandbox::policy::switches::kNoSandbox)) {
    return;
  }
  base::HistogramTester histogram_tester;
  RenderProcessHost* process =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          ShellContentBrowserClient::Get()->browser_context(), nullptr);
  RenderProcessHostWatcher process_watcher(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
  process->Init();
  process_watcher.Wait();
  EXPECT_TRUE(process->IsReady());
  histogram_tester.ExpectUniqueSample(
      "BrowserRenderProcessHost.SuspendedChild.UserExecutionRecorded", false,
      1);
  histogram_tester.ExpectUniqueSample(
      "BrowserRenderProcessHost.SuspendedChild.KernelExecutionRecorded", false,
      1);
  process->Cleanup();
}

class RenderProcessHostWriteableFileTest
    : public RenderProcessHostTestBase,
      public ::testing::WithParamInterface</*add_no_execute_flags=*/bool> {
 protected:
  bool ShouldMarkNoExecute() { return GetParam(); }
};

// This test verifies that the renderer process is wired up correctly with the
// mojo invitation flag that indicates that it's untrusted. The other half of
// this test that verifies that a security violation actually causes a DCHECK
// lives in mojo/core, and can't live here as death tests are not supported for
// browser tests.
IN_PROC_BROWSER_TEST_P(RenderProcessHostWriteableFileTest,
                       PassUnsafeWriteableExecutableFile) {
  // This test only works if DCHECKs are enabled.
#if !DCHECK_IS_ON()
  GTEST_SKIP();
#else
  // This test only works if the renderer process is sandboxed.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          sandbox::policy::switches::kNoSandbox)) {
    GTEST_SKIP();
  }

  base::ScopedAllowBlockingForTesting allow_blocking;

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();

  mojo::Remote<mojom::TestService> test_service;
  rph->BindReceiver(test_service.BindNewPipeAndPassReceiver());

  uint32_t flags = base::File::FLAG_OPEN_ALWAYS | base::File::FLAG_READ |
                   base::File::FLAG_WRITE;
  if (ShouldMarkNoExecute()) {
    flags = base::File::AddFlagsForPassingToUntrustedProcess(flags);
  }

  base::FilePath file_path;
  base::CreateTemporaryFile(&file_path);
  base::File temp_file_writeable(file_path, flags);
  ASSERT_TRUE(temp_file_writeable.IsValid());

  bool error_was_called = false;
  mojo::SetUnsafeFileHandleCallbackForTesting(
      base::BindLambdaForTesting([&error_was_called]() -> bool {
        error_was_called = true;
        return true;
      }));

  base::RunLoop run_loop;
  test_service->PassWriteableFile(std::move(temp_file_writeable),
                                  run_loop.QuitClosure());
  run_loop.Run();

  bool should_violation_occur = !ShouldMarkNoExecute();
  EXPECT_EQ(should_violation_occur, error_was_called);
#endif  // DCHECK_IS_ON()
}

INSTANTIATE_TEST_SUITE_P(All,
                         RenderProcessHostWriteableFileTest,
                         /*add_no_execute_flags=*/testing::Bool());

#endif  // BUILDFLAG(IS_WIN)

// This test verifies that the Pseudonymization salt that is generated in the
// browser process is correctly synchronized with a child process, in this case,
// two separate renderer processes.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       SetPseudonymizationSaltSynchronized) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Ensure all sites get dedicated processes during the test.
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  // Create two renderer processes.
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/simple_page.html")));
  RenderProcessHost* rph1 =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  Shell* second_shell = CreateBrowser();
  EXPECT_TRUE(NavigateToURL(second_shell, embedded_test_server()->GetURL(
                                              "b.com", "/simple_page.html")));
  RenderProcessHost* rph2 =
      second_shell->web_contents()->GetPrimaryMainFrame()->GetProcess();

  // This test needs two processes.
  EXPECT_NE(rph1->GetProcess().Pid(), rph2->GetProcess().Pid());

  const std::string test_string = "testing123";
  uint32_t browser_result =
      PseudonymizationUtil::PseudonymizeStringForTesting(test_string);

  for (RenderProcessHost* rph : {rph1, rph2}) {
    mojo::Remote<mojom::TestService> service;
    rph->BindReceiver(service.BindNewPipeAndPassReceiver());

    base::RunLoop run_loop;

    std::optional<uint32_t> renderer_result = std::nullopt;
    service->PseudonymizeString(
        test_string, base::BindLambdaForTesting([&](uint32_t result) {
          renderer_result = result;
          run_loop.Quit();
        }));
    run_loop.Run();

    ASSERT_TRUE(renderer_result.has_value());
    EXPECT_EQ(*renderer_result, browser_result);
  }
}

// This test verifies that the pseudonymization salt passed via shared memory
// at process launch time is correctly initialized and matches the browser
// process salt. This is a more direct test than
// SetPseudonymizationSaltSynchronized which tests via pseudonymization output.
// See https://crbug.com/40850085.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       PseudonymizationSaltSharedMemoryConsistency) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Ensure all sites get dedicated processes during the test.
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  // Get the browser's salt value.
  uint32_t browser_salt = GetPseudonymizationSalt();
  ASSERT_NE(0u, browser_salt) << "Browser salt should be initialized";

  // Create two renderer processes on different sites.
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("a.com", "/simple_page.html")));
  RenderProcessHost* rph1 =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();

  Shell* second_shell = CreateBrowser();
  EXPECT_TRUE(NavigateToURL(second_shell, embedded_test_server()->GetURL(
                                              "b.com", "/simple_page.html")));
  RenderProcessHost* rph2 =
      second_shell->web_contents()->GetPrimaryMainFrame()->GetProcess();

  // Verify we have two distinct processes.
  EXPECT_NE(rph1->GetProcess().Pid(), rph2->GetProcess().Pid());

  for (RenderProcessHost* rph : {rph1, rph2}) {
    mojo::Remote<mojom::TestService> service;
    rph->BindReceiver(service.BindNewPipeAndPassReceiver());

    // Verify salt is initialized in the renderer (should be true because
    // salt is passed via shared memory at launch, before mojo IPC).
    {
      base::test::TestFuture<bool> future;
      service->IsPseudonymizationSaltInitialized(future.GetCallback());
      EXPECT_TRUE(future.Get())
          << "Salt should be initialized in renderer via shared memory";
    }

    // Verify the renderer's salt value matches the browser's.
    {
      base::test::TestFuture<uint32_t> future;
      service->GetPseudonymizationSalt(future.GetCallback());
      EXPECT_EQ(future.Get(), browser_salt)
          << "Renderer salt should match browser salt";
    }
  }
}

// This test verifies that a renderer process is correctly sandboxed.
IN_PROC_BROWSER_TEST_F(RenderProcessHostTestBase, IsSandboxed) {
  RenderProcessHost* rph =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          ShellContentBrowserClient::Get()->browser_context(),
          /*site_instance=*/nullptr);
  ASSERT_TRUE(rph->Init());

  mojo::Remote<mojom::TestService> service;
  rph->BindReceiver(service.BindNewPipeAndPassReceiver());

  base::test::TestFuture<bool> future;
  service->IsProcessSandboxed(future.GetCallback());
  ASSERT_TRUE(future.Take());
}

class CreationObserver : public RenderProcessHostCreationObserver {
 public:
  explicit CreationObserver(
      base::RepeatingClosure closure = base::RepeatingClosure())
      : closure_(std::move(closure)) {}

  // content::RenderProcessHostCreationObserver:
  void OnRenderProcessHostCreated(RenderProcessHost* process_host) override {
    if (closure_) {
      closure_.Run();
    }
  }

 private:
  base::RepeatingClosure closure_;
};

IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, HostCreationObserved) {
  int created_count = 0;
  CreationObserver creation_observer(
      base::BindLambdaForTesting([&created_count]() { ++created_count; }));
  RenderProcessHost* process =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          ShellContentBrowserClient::Get()->browser_context(), nullptr);
  RenderProcessHostWatcher process_watcher(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
  process->Init();
  process_watcher.Wait();
  ASSERT_TRUE(process->IsReady());
  EXPECT_EQ(1, created_count);
  process->Cleanup();
}

// Notification of RenderProcessHost creation should not crash if creation
// observers are added during notification of another creation observer.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       HostCreationObserversAddedDuringNotification) {
  std::vector<std::unique_ptr<CreationObserver>> added_creation_observers;
  const int kObserversToAdd = 1000;
  int added_observer_notification_count = 0;
  const auto increment_added_observer_notification_count =
      base::BindLambdaForTesting([&added_observer_notification_count]() {
        ++added_observer_notification_count;
      });
  CreationObserver creation_observer1(base::BindLambdaForTesting(
      [&added_creation_observers,
       increment_added_observer_notification_count]() {
        for (int i = 0; i < kObserversToAdd; ++i) {
          added_creation_observers.push_back(std::make_unique<CreationObserver>(
              increment_added_observer_notification_count));
        }
      }));
  CreationObserver creation_observer2;

  RenderProcessHost* process =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          ShellContentBrowserClient::Get()->browser_context(), nullptr);
  RenderProcessHostWatcher process_watcher(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
  process->Init();
  process_watcher.Wait();
  EXPECT_TRUE(process->IsReady());
  EXPECT_EQ(kObserversToAdd, added_observer_notification_count);
  process->Cleanup();
}

// Notification of RenderProcessHost creation should not crash if a creation
// observer is destroyed during notification of another creation observer.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       HostCreationObserversDestroyedDuringNotification) {
  base::OnceClosure destroy_second_observer;
  CreationObserver creation_observer1(
      base::BindLambdaForTesting([&destroy_second_observer]() {
        std::move(destroy_second_observer).Run();
      }));
  auto creation_observer2 = std::make_unique<CreationObserver>();
  destroy_second_observer = base::BindLambdaForTesting(
      [&creation_observer2]() { creation_observer2.reset(); });

  RenderProcessHost* process =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          ShellContentBrowserClient::Get()->browser_context(), nullptr);
  RenderProcessHostWatcher process_watcher(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
  process->Init();
  process_watcher.Wait();
  EXPECT_TRUE(process->IsReady());
  EXPECT_EQ(nullptr, creation_observer2.get());
  process->Cleanup();
}

namespace {

bool FetchScript(Shell* shell, GURL url) {
  EvalJsResult result = EvalJs(shell, JsReplace(R"(
      new Promise(resolve => {
        const script = document.createElement("script");
        script.src = $1;
        script.onerror = () => resolve("error");
        script.onload = () => resolve("fetched");
        document.body.appendChild(script);
      });
    )",
                                                url));
  return result.ExtractString() == "fetched";
}

}  // namespace

// Tests that BrowsingDataRemover clears renderer's in-memory resource cache.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, ClearResourceCache) {
  constexpr const char* kScriptPath = "/cacheable.js";

  // Count the number of requests from the renderer. This doesn't count requests
  // that are served via the renderer's in-memory cache.
  size_t num_script_requests_from_renderer = 0;
  embedded_test_server()->RegisterRequestMonitor(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request) {
        if (request.relative_url == kScriptPath) {
          ++num_script_requests_from_renderer;
        }
      }));

  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL kUrl = embedded_test_server()->GetURL("/title1.html");
  const GURL kScriptUrl = embedded_test_server()->GetURL(kScriptPath);

  EXPECT_TRUE(NavigateToURL(shell(), kUrl));

  // The first fetch. The renderer's in-memory cache doesn't contain a response
  // so the counter should be incremented.
  EXPECT_TRUE(FetchScript(shell(), kScriptUrl));
  ASSERT_EQ(num_script_requests_from_renderer, 1u);

  // The second fetch. The response will be served from the renderer's in-memory
  // cache. The counter should not be incremented.
  EXPECT_TRUE(FetchScript(shell(), kScriptUrl));
  ASSERT_EQ(num_script_requests_from_renderer, 1u);

  // Clear the renderer's in-memory cache.
  BrowsingDataRemover* remover =
      shell()->web_contents()->GetBrowserContext()->GetBrowsingDataRemover();
  BrowsingDataRemoverCompletionObserver observer(remover);
  remover->RemoveAndReply(
      /*delete_begin=*/base::Time(), /*delete_end=*/base::Time::Max(),
      BrowsingDataRemover::DATA_TYPE_CACHE,
      BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB, &observer);
  observer.BlockUntilCompletion();

  // Fetch again. The response in the renderer's in-memory cache was evicted so
  // the counter should be incremented.
  EXPECT_TRUE(FetchScript(shell(), kScriptUrl));
  ASSERT_EQ(num_script_requests_from_renderer, 2u);
}

// Tests that RenderProcessHost reuse works correctly even if the site URL of a
// URL changes.
// TODO(crbug.com/460621062): Re-enable the test
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, DISABLED_ReuseSiteURLChanges) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL kUrl = embedded_test_server()->GetURL("/title1.html");
  const GURL kModifiedSiteUrl("custom-scheme://custom");

  // At first, trying to get a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return a new process.
  BrowserContext* context = shell()->web_contents()->GetBrowserContext();
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(context, kUrl);
  FrameTreeNode* root = static_cast<WebContentsImpl*>(shell()->web_contents())
                            ->GetPrimaryFrameTree()
                            .root();
  EXPECT_NE(root->current_frame_host()->GetProcess(),
            site_instance->GetProcess());

  // Have the main frame navigate to the first url. Getting a RenderProcessHost
  // with the kReusePendingOrCommittedSite policy should now return the
  // process of the main RFH.
  EXPECT_TRUE(NavigateToURL(shell(), kUrl));
  site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(context, kUrl);
  EXPECT_EQ(root->current_frame_host()->GetProcess(),
            site_instance->GetProcess());

  // Install the custom ContentBrowserClient. Site URLs are now modified.
  // Getting a RenderProcessHost with the kReusePendingOrCommittedSite policy
  // should no longer return the process of the main RFH, as the RFH is
  // registered with the normal site URL.
  {
    EffectiveURLContentBrowserTestContentBrowserClient modified_client(
        kUrl, kModifiedSiteUrl,
        /* requires_dedicated_process */ false);
    site_instance =
        SiteInstanceImpl::CreateReusableInstanceForTesting(context, kUrl);
    EXPECT_NE(root->current_frame_host()->GetProcess(),
              site_instance->GetProcess());

    RenderFrameDeletedObserver observer(
        shell()->web_contents()->GetPrimaryMainFrame());
    // Reload. Getting a RenderProcessHost with the
    // kReusePendingOrCommittedSite policy should now return the process of
    // the main RFH, as it is now registered with the modified site URL.
    shell()->web_contents()->GetController().Reload(ReloadType::NORMAL, false);
    EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
    // TODO(crbug.com/40192071): At this point, the main frame should swap to a
    // new SiteInstance with the modified site URL, but it unexpectedly stays in
    // the old SiteInstance and process. Without waiting for the RFH
    // destruction, most of the subsequent expectations still accidentally pass,
    // except for the one about no process reuse after the custom
    // ContentBrowserClient is removed. For now, work around this by waiting for
    // the old RFH to be deleted here, which avoids the main frame process being
    // associated with the old site URL and later interfering with process reuse
    // decisions. When this bug is fixed, this observer should be removed, and
    // new expectations should be added here to ensure that we swap to a fresh
    // SiteInstance and process after the reload
    observer.WaitUntilDeleted();
    site_instance =
        SiteInstanceImpl::CreateReusableInstanceForTesting(context, kUrl);
    EXPECT_EQ(root->current_frame_host()->GetProcess(),
              site_instance->GetProcess());
  }

  // Remove the custom ContentBrowserClient. Site URLs are back to normal.
  // Getting a RenderProcessHost with the kReusePendingOrCommittedSite policy
  // should no longer return the process of the main RFH, as it is registered
  // with the modified site URL.
  site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(context, kUrl);
  EXPECT_NE(root->current_frame_host()->GetProcess(),
            site_instance->GetProcess());

  // Reload. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should now return the process of the
  // main RFH, as it is now registered with the regular site URL.
  shell()->web_contents()->GetController().Reload(ReloadType::NORMAL, false);
  EXPECT_TRUE(WaitForLoadStop(shell()->web_contents()));
  site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(context, kUrl);
  EXPECT_EQ(root->current_frame_host()->GetProcess(),
            site_instance->GetProcess());
}

// Test is flaky on Android bots: https://crbug.com/465476682
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_FastShutdownWithSingleOutermostMainFrame \
  DISABLED_FastShutdownWithSingleOutermostMainFrame
#else
#define MAYBE_FastShutdownWithSingleOutermostMainFrame \
  FastShutdownWithSingleOutermostMainFrame
#endif
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       MAYBE_FastShutdownWithSingleOutermostMainFrame) {
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());
  ASSERT_TRUE(embedded_test_server()->Start());

  // Create a frame tree structure with 3 nested iframes, 2 of which live
  // in the same process as the outermost main frame.
  const GURL url_a = embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b(a))");
  ASSERT_TRUE(NavigateToURL(shell(), url_a));
  RenderFrameHost* const rfh_a = shell()->web_contents()->GetPrimaryMainFrame();
  std::vector<RenderFrameHost*> process_a_frames =
      CollectAllRenderFrameHosts(rfh_a);
  EXPECT_EQ(process_a_frames.size(), 3u);

  RenderProcessHost* rph_a = rfh_a->GetProcess();
  EXPECT_TRUE(rph_a->IsInitializedAndNotDead());
  EXPECT_TRUE(rfh_a->IsRenderFrameLive());

  // Request a fast shutdown conditioned on a single outermost main frame.
  FastShutdownExitObserver fast_shutdown_observer(rph_a);
  rph_a->FastShutdownIfPossible(/*page_count=*/1,
                                /*skip_unload_handlers=*/false,
                                /*ignore_workers=*/false,
                                /*ignore_keep_alive=*/false,
                                /*ignore_pending_reuse=*/false,
                                /*use_outermost_main_frame_check=*/true);

  // Verify the fast shutdown was completed successfully.
  EXPECT_EQ(1, fast_shutdown_observer.fast_shutdown_exit_count());
  EXPECT_FALSE(rph_a->IsInitializedAndNotDead());
  EXPECT_FALSE(rfh_a->IsRenderFrameLive());

  // Navigate the main frame to clear away the observer's RenderProcessHost.
  const GURL url_b(embedded_test_server()->GetURL("b.com", "/title1.html"));
  RenderProcessHostWatcher cleanup_observer(
      rph_a, RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  EXPECT_TRUE(NavigateToURL(shell(), url_b));
  cleanup_observer.Wait();
}

class RenderProcessHostTestWithBFCache : public RenderProcessHostTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kBackForwardCache, {}},
         {kBackForwardCacheNoTimeEviction, {}}},
        // Allow BackForwardCache for all devices regardless of their memory.
        {features::kBackForwardCacheMemoryControls});
    RenderProcessHostTest::SetUpCommandLine(command_line);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Test is flaky on Android bots: https://crbug.com/465476682
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_FastShutdownWithSingleOutermostMainFrameBFCache \
  DISABLED_FastShutdownWithSingleOutermostMainFrameBFCache
#else
#define MAYBE_FastShutdownWithSingleOutermostMainFrameBFCache \
  FastShutdownWithSingleOutermostMainFrameBFCache
#endif
IN_PROC_BROWSER_TEST_P(RenderProcessHostTestWithBFCache,
                       MAYBE_FastShutdownWithSingleOutermostMainFrameBFCache) {
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());
  ASSERT_TRUE(embedded_test_server()->Start());

  WebContentsImpl* wc = static_cast<WebContentsImpl*>(shell()->web_contents());
  BackForwardCacheImpl& back_forward_cache =
      wc->GetController().GetBackForwardCache();

  // The BFCache should start empty.
  EXPECT_TRUE(back_forward_cache.GetEntries().empty());

  const GURL url1(embedded_test_server()->GetURL("a.com", "/title1.html"));
  const GURL url2(embedded_test_server()->GetURL("a.com", "/title2.html"));

  // Navigate to url1.
  EXPECT_TRUE(NavigateToURL(shell(), url1));
  RenderFrameHostImplWrapper rfh1(wc->GetPrimaryMainFrame());
  RenderProcessHost* process = rfh1->GetProcess();
  RenderFrameDeletedObserver delete_observer_rfh1(rfh1.get());
  EXPECT_TRUE(process->IsInitializedAndNotDead());

  // Navigate to url2, the frame hosting url1 should be moved to the BFCache.
  EXPECT_TRUE(NavigateToURL(shell(), url2));
  EXPECT_FALSE(delete_observer_rfh1.deleted());
  EXPECT_TRUE(rfh1->IsInBackForwardCache());
  EXPECT_EQ(1u, back_forward_cache.GetEntries().size());

  RenderFrameHostImplWrapper rfh2(wc->GetPrimaryMainFrame());
  EXPECT_EQ(rfh2->GetProcess(), process);
  EXPECT_TRUE(process->IsInitializedAndNotDead());

  int same_process_rfh_count = 0;
  process->ForEachRenderFrameHost(
      [&same_process_rfh_count](RenderFrameHost* rfh) {
        ++same_process_rfh_count;
      });
  EXPECT_EQ(same_process_rfh_count, 2);

  FastShutdownExitObserver fast_shutdown_observer(process);
  process->FastShutdownIfPossible(/*page_count=*/1,
                                  /*skip_unload_handlers=*/false,
                                  /*ignore_workers=*/false,
                                  /*ignore_keep_alive=*/false,
                                  /*ignore_pending_reuse=*/false,
                                  /*use_outermost_main_frame_check=*/true);

  EXPECT_EQ(1, fast_shutdown_observer.fast_shutdown_exit_count());
  EXPECT_FALSE(process->IsInitializedAndNotDead());

  // Navigate the main frame to clear away the observer's RenderProcessHost.
  const GURL url3(embedded_test_server()->GetURL("b.com", "/title1.html"));
  RenderProcessHostWatcher cleanup_observer(
      process, RenderProcessHostWatcher::WATCH_FOR_HOST_DESTRUCTION);
  EXPECT_TRUE(NavigateToURL(shell(), url3));
  cleanup_observer.Wait();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    RenderProcessHostTestWithBFCache,
    testing::Values(false, true),
    [](const testing::TestParamInfo<RenderProcessHostTest::ParamType>& info) {
      return info.param ? "KeepAliveInBrowserMigration" : "Default";
    });

class PreEstablishGpuChannelRenderProcessHostTest
    : public RenderProcessHostTestBase,
      public ::testing::WithParamInterface<bool> {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    if (!UseGpuCompositing()) {
      command_line->AppendSwitch(switches::kDisableGpu);
    }
  }

 protected:
  bool WaitForGpuChannelEstablishment() {
    auto* rphi = static_cast<RenderProcessHostImpl*>(
        shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());
    auto* gpu_client = rphi->GetGpuClient();

    base::test::TestFuture<bool> success_future;
    gpu_client->SetEstablishGpuChannelCallbackForTesting(
        success_future.GetCallback());
    return success_future.Get();
  }

  bool UseGpuCompositing() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(
    All,
    PreEstablishGpuChannelRenderProcessHostTest,
// ChromeOS and Android don't support software compositing.
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID)
    testing::Bool(),
#else
    testing::Values(true),
#endif
    [](const testing::TestParamInfo<
        PreEstablishGpuChannelRenderProcessHostTest::ParamType>& info) {
      return info.param ? "WithGpuCompositing" : "WithoutGpuCompositing";
    });

IN_PROC_BROWSER_TEST_P(PreEstablishGpuChannelRenderProcessHostTest,
                       PreEstablishedChannelIsDroppedOnGpuCrash) {
  // Hide WebContents to prevent renderer from using pre-established gpu channel
  // right away.
  shell()->web_contents()->WasHidden();
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  shell()->LoadURL(test_url);
  ASSERT_TRUE(WaitForGpuChannelEstablishment());

  // Kill gpu process and check that gpu channel is re-requested.
  KillGpuProcess();
  shell()->web_contents()->WasShown();
  EXPECT_TRUE(WaitForGpuChannelEstablishment());
}

#if BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)
class FakeOOPVideoDecoderFactoryService
    : public media::mojom::InterfaceFactory {
 public:
  FakeOOPVideoDecoderFactoryService() = default;
  FakeOOPVideoDecoderFactoryService(const FakeOOPVideoDecoderFactoryService&) =
      delete;
  FakeOOPVideoDecoderFactoryService& operator=(
      const FakeOOPVideoDecoderFactoryService&) = delete;
  ~FakeOOPVideoDecoderFactoryService() override = default;

  // media::mojom::InterfaceFactory implementation.
  void CreateVideoDecoderWithTracker(
      mojo::PendingReceiver<media::mojom::VideoDecoder> receiver,
      mojo::PendingRemote<media::mojom::VideoDecoderTracker> tracker) final {
    video_decoders_.Add(
        std::make_unique<FakeOOPVideoDecoderService>(std::move(tracker)),
        std::move(receiver));
  }

  void CreateAudioDecoder(
      mojo::PendingReceiver<media::mojom::AudioDecoder> receiver) final {}
  void CreateVideoDecoder(
      mojo::PendingReceiver<media::mojom::VideoDecoder> receiver,
      mojo::PendingRemote<media::mojom::VideoDecoder> dst_video_decoder) final {
  }
  void CreateAudioEncoder(
      mojo::PendingReceiver<media::mojom::AudioEncoder> receiver) final {}
  void CreateDefaultRenderer(
      const std::string& audio_device_id,
      mojo::PendingReceiver<media::mojom::Renderer> receiver) final {}
  void CreateCdm(const media::CdmConfig& cdm_config,
                 CreateCdmCallback callback) final {}

 private:
  class FakeOOPVideoDecoderService : public media::mojom::VideoDecoder {
   public:
    explicit FakeOOPVideoDecoderService(
        mojo::PendingRemote<media::mojom::VideoDecoderTracker> tracker)
        : tracker_(std::move(tracker)) {}
    FakeOOPVideoDecoderService(const FakeOOPVideoDecoderService&) = delete;
    FakeOOPVideoDecoderService& operator=(const FakeOOPVideoDecoderService&) =
        delete;
    ~FakeOOPVideoDecoderService() override = default;

    // media::mojom::VideoDecoder implementation.
    void GetSupportedConfigs(GetSupportedConfigsCallback callback) final {
      std::move(callback).Run({}, media::VideoDecoderType::kTesting);
    }
    void Construct(
        mojo::PendingAssociatedRemote<media::mojom::VideoDecoderClient>
            video_decoder_client_remote,
        mojo::PendingRemote<media::mojom::MediaLog> media_log_remote,
        mojo::PendingReceiver<media::mojom::VideoFrameHandleReleaser>
            video_frame_handle_releaser_receiver,
        mojo::ScopedDataPipeConsumerHandle decoder_buffer_pipe,
        media::mojom::CommandBufferIdPtr command_buffer_id,
        const gfx::ColorSpace& target_color_space) final {}
    void Initialize(const media::VideoDecoderConfig& config,
                    bool low_delay,
                    media::mojom::CdmPtr cdm,
                    InitializeCallback callback) final {}
    void Decode(media::mojom::DecoderBufferPtr buffer,
                DecodeCallback callback) final {}
    void Reset(ResetCallback callback) final {}
    void OnOverlayInfoChanged(const media::OverlayInfo& overlay_info) final {}

   private:
    mojo::Remote<media::mojom::VideoDecoderTracker> tracker_;
  };

  mojo::UniqueReceiverSet<media::mojom::VideoDecoder> video_decoders_;
};

class RenderProcessHostTestOOPVideoDecoderTest
    : public RenderProcessHostTestBase {
 public:
  RenderProcessHostTestOOPVideoDecoderTest()
      : video_decoder_factory_receiver_(&oop_video_decoder_factory_service_) {}

  void SetUpOnMainThread() override {
    RenderProcessHostImpl::SetVideoDecoderFactoryCreationCBForTesting(
        video_decoder_factory_creation_cb_.Get());
    RenderProcessHostImpl::SetVideoDecoderEventCBForTesting(
        video_decoder_event_cb_.Get());

#if BUILDFLAG(PLATFORM_HAS_OPTIONAL_HEVC_DECODE_SUPPORT)
    // When Chrome is compiled with
    // BUILDFLAG(PLATFORM_HAS_OPTIONAL_HEVC_DECODE_SUPPORT), renderer processes
    // need a media::mojom::VideoDecoder during startup in order to query for
    // supported configurations (see content::RenderMediaClient::Initialize()).
    // With OOP-VD, this should cause the creation of a media::InterfaceFactory
    // in order to create the corresponding media::mojom::VideoDecoder. When the
    // supported configurations are obtained, the
    // renderer-process-to-GPU-process media::mojom::VideoDecoder connection and
    // the GPU-process-to-utility-process media::mojom::VideoDecoder connection
    // should be torn down thus causing the termination of the
    // media::mojom::InterfaceFactory connection. Here, we set up expectations
    // for that.
    base::RunLoop run_loop;
    {
      InSequence seq;
      EXPECT_CALL(video_decoder_factory_creation_cb_, Run(_))
          .WillOnce([&](mojo::PendingReceiver<media::mojom::InterfaceFactory>
                            receiver) {
            video_decoder_factory_receiver_.Bind(std::move(receiver));
            video_decoder_factory_receiver_.set_disconnect_handler(
                video_decoder_factory_disconnect_cb_.Get());
          });
      EXPECT_CALL(video_decoder_event_cb_,
                  Run(RenderProcessHostImpl::VideoDecoderEvent::
                          kAllDecodersDisconnected));
      EXPECT_CALL(video_decoder_factory_disconnect_cb_, Run()).WillOnce([&]() {
        video_decoder_factory_receiver_.reset();
        run_loop.Quit();
      });
    }
#endif  // BUILDFLAG(PLATFORM_HAS_OPTIONAL_HEVC_DECODE_SUPPORT)

    rph_ = RenderProcessHostImpl::CreateRenderProcessHostForTesting(
        ShellContentBrowserClient::Get()->browser_context(), nullptr);
    ASSERT_TRUE(rph_->Init());
    rph_initialized_ = true;

#if BUILDFLAG(PLATFORM_HAS_OPTIONAL_HEVC_DECODE_SUPPORT)
    run_loop.Run();
    ASSERT_TRUE(VerifyAndClearExpectations());
#endif  // BUILDFLAG(PLATFORM_HAS_OPTIONAL_HEVC_DECODE_SUPPORT)
  }

  void TearDownOnMainThread() override {
    // Reset the |video_decoder_factory_receiver_| so that the
    // disconnection callback is not called on tear down.
    video_decoder_factory_receiver_.reset();
    if (rph_initialized_) {
      rph_->Cleanup();
    }
    rph_ = nullptr;
  }

 protected:
  bool VerifyAndClearExpectations() {
    // Note: we verify and clear the expectations for all the mocks. We
    // intentionally don't early out if verifying one mock fails.
    bool result =
        Mock::VerifyAndClearExpectations(&video_decoder_factory_creation_cb_);
    result = Mock::VerifyAndClearExpectations(
                 &video_decoder_factory_disconnect_cb_) &&
             result;
    result =
        Mock::VerifyAndClearExpectations(&video_decoder_event_cb_) && result;
    return result;
  }

  StrictMock<base::MockRepeatingCallback<
      RenderProcessHostImpl::VideoDecoderFactoryCreationCB::RunType>>
      video_decoder_factory_creation_cb_;
  StrictMock<base::MockOnceCallback<void()>>
      video_decoder_factory_disconnect_cb_;
  StrictMock<base::MockRepeatingCallback<
      RenderProcessHostImpl::VideoDecoderEventCB::RunType>>
      video_decoder_event_cb_;

  FakeOOPVideoDecoderFactoryService oop_video_decoder_factory_service_;
  mojo::Receiver<media::mojom::InterfaceFactory>
      video_decoder_factory_receiver_;

  raw_ptr<RenderProcessHost> rph_ = nullptr;
  bool rph_initialized_ = false;
};

// Ensures that the InterfaceFactory connection is terminated after a
// delay once all the VideoDecoders created with it have disconnected.
IN_PROC_BROWSER_TEST_F(RenderProcessHostTestOOPVideoDecoderTest,
                       FactoryIsResetAfterDelay) {
  ASSERT_FALSE(Test::HasFailure());

  // First, let's ask the RPH to establish a VideoDecoder connection. This
  // should cause the RPH's InterfaceFactory to be bound.
  EXPECT_CALL(video_decoder_factory_creation_cb_, Run(_))
      .WillOnce(
          [&](mojo::PendingReceiver<media::mojom::InterfaceFactory> receiver) {
            video_decoder_factory_receiver_.Bind(std::move(receiver));
            video_decoder_factory_receiver_.set_disconnect_handler(
                video_decoder_factory_disconnect_cb_.Get());
          });
  mojo::PendingRemote<media::mojom::VideoDecoder> video_decoder_remote;
  rph_->CreateOOPVideoDecoder(
      video_decoder_remote.InitWithNewPipeAndPassReceiver());
  ASSERT_TRUE(VerifyAndClearExpectations());

  // Now, let's destroy the VideoDecoder connection. Since this was the
  // only VideoDecoder connection, destroying it should cause the RPH's
  // InterfaceFactory connection to die after a delay.
  base::RunLoop run_loop;
  base::ElapsedTimer reset_video_decoder_factory_timer;
  {
    InSequence seq;
    EXPECT_CALL(video_decoder_event_cb_,
                Run(RenderProcessHostImpl::VideoDecoderEvent::
                        kAllDecodersDisconnected));
    EXPECT_CALL(video_decoder_factory_disconnect_cb_, Run()).WillOnce([&]() {
      run_loop.Quit();
    });
  }
  video_decoder_remote.reset();
  run_loop.Run();
  EXPECT_GE(reset_video_decoder_factory_timer.Elapsed(), base::Seconds(3));
}

// Ensures that the timer that destroys the InterfaceFactory connection
// when all VideoDecoder connections die is stopped if a request to
// connect another VideoDecoder is received soon enough.
IN_PROC_BROWSER_TEST_F(RenderProcessHostTestOOPVideoDecoderTest,
                       FactoryResetTimerIsStoppedOnRequestBeforeResetDelay) {
  ASSERT_FALSE(Test::HasFailure());

  // First, let's ask the RPH to establish a VideoDecoder connection. This
  // should cause the RPH's InterfaceFactory to be bound.
  EXPECT_CALL(video_decoder_factory_creation_cb_, Run(_))
      .WillOnce(
          [&](mojo::PendingReceiver<media::mojom::InterfaceFactory> receiver) {
            video_decoder_factory_receiver_.Bind(std::move(receiver));
            video_decoder_factory_receiver_.set_disconnect_handler(
                video_decoder_factory_disconnect_cb_.Get());
          });
  mojo::PendingRemote<media::mojom::VideoDecoder> video_decoder_remote;
  rph_->CreateOOPVideoDecoder(
      video_decoder_remote.InitWithNewPipeAndPassReceiver());
  ASSERT_TRUE(VerifyAndClearExpectations());

  // Now, let's destroy the VideoDecoder connection. Since this was the
  // only VideoDecoder connection, destroying it should trigger a
  // kAllDecodersDisconnected event.
  base::RunLoop run_loop_1;
  EXPECT_CALL(
      video_decoder_event_cb_,
      Run(RenderProcessHostImpl::VideoDecoderEvent::kAllDecodersDisconnected))
      .WillOnce([&]() { run_loop_1.Quit(); });
  video_decoder_remote.reset();
  run_loop_1.Run();
  ASSERT_TRUE(VerifyAndClearExpectations());

  // Now, let's request another VideoDecoder connection immediately. This
  // should stop the timer that resets the factory.
  EXPECT_CALL(
      video_decoder_event_cb_,
      Run(RenderProcessHostImpl::VideoDecoderEvent::kFactoryResetTimerStopped));
  rph_->CreateOOPVideoDecoder(
      video_decoder_remote.InitWithNewPipeAndPassReceiver());
  ASSERT_TRUE(VerifyAndClearExpectations());

  // Finally, let's wait a few seconds (longer than the delay configured for the
  // timer that kills the InterfaceFactory connection). Because the
  // |video_decoder_factory_disconnect_cb_| is a StrictMock, this should
  // detect that the InterfaceFactory connection doesn't die.
  base::RunLoop run_loop_2;
  GetUIThreadTaskRunner()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](base::OnceClosure quit_closure) { std::move(quit_closure).Run(); },
          run_loop_2.QuitClosure()),
      base::Seconds(5));
  run_loop_2.Run();
  ASSERT_TRUE(VerifyAndClearExpectations());
}
#endif  // BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)

// Asserts RenderProcessHosts are configured to reflect the embedder's policy
// defined by `ContentBrowserClient::DisallowV8FeatureFlagOverridesForSite()`.
// TODO(crbug.com/420278695): Flaky on TSan.
#if defined(THREAD_SANITIZER)
#define MAYBE_DisallowV8FeatureFlagOverridesAppliedToHosts \
  DISABLED_DisallowV8FeatureFlagOverridesAppliedToHosts
#else
#define MAYBE_DisallowV8FeatureFlagOverridesAppliedToHosts \
  DisallowV8FeatureFlagOverridesAppliedToHosts
#endif
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest,
                       MAYBE_DisallowV8FeatureFlagOverridesAppliedToHosts) {
  class DisallowV8FeatureOverridesContentBrowserClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    // ContentBrowserTestContentBrowserClient:
    bool DisallowV8FeatureFlagOverridesForSite(const GURL& site_url) override {
      return site_url.GetHost() == "a.com";
    }
  };
  DisallowV8FeatureOverridesContentBrowserClient content_browser_client;

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_a(embedded_test_server()->GetURL("a.com", "/title1.html"));
  const GURL url_b(embedded_test_server()->GetURL("b.com", "/title1.html"));

  BrowserContext* browser_context =
      ShellContentBrowserClient::Get()->browser_context();
  scoped_refptr<SiteInstanceImpl> site_instance_a =
      SiteInstanceImpl::CreateForTesting(browser_context, url_a);
  scoped_refptr<SiteInstanceImpl> site_instance_b =
      SiteInstanceImpl::CreateForTesting(browser_context, url_b);

  RenderProcessHost* process_a =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          browser_context, site_instance_a.get());
  RenderProcessHost* process_b =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          browser_context, site_instance_b.get());
  process_a->Init();
  process_b->Init();

  EXPECT_TRUE(process_a->DisallowV8FeatureFlagOverrides());
  EXPECT_FALSE(process_b->DisallowV8FeatureFlagOverrides());

  process_a->Cleanup();
  process_b->Cleanup();
}

// Asserts RenderProcessHosts are configured to reflect the embedder's policy
// defined by `ContentBrowserClient::ShouldUseTopChromeWebUIProcess()`.
IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, ForTopChromeWebUIAppliedToHosts) {
  class ForTopChromeWebUIContentBrowserClient
      : public ContentBrowserTestContentBrowserClient {
   public:
    // ContentBrowserTestContentBrowserClient:
    bool ShouldUseTopChromeWebUIProcess(const GURL& site_url) override {
      return site_url == GURL("chrome://initial-webui-test-scheme");
    }
  };
  ForTopChromeWebUIContentBrowserClient content_browser_client;

  const GURL url_a("chrome://initial-webui-test-scheme");
  const GURL url_b("http://b.com");

  BrowserContext* browser_context =
      ShellContentBrowserClient::Get()->browser_context();
  scoped_refptr<SiteInstanceImpl> site_instance_a =
      SiteInstanceImpl::CreateForTesting(browser_context, url_a);
  scoped_refptr<SiteInstanceImpl> site_instance_b =
      SiteInstanceImpl::CreateForTesting(browser_context, url_b);

  RenderProcessHost* process_a =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          browser_context, site_instance_a.get());
  RenderProcessHost* process_b =
      RenderProcessHostImpl::CreateRenderProcessHostForTesting(
          browser_context, site_instance_b.get());
  process_a->Init();
  process_b->Init();

  EXPECT_TRUE(
      static_cast<RenderProcessHostImpl*>(process_a)->IsForTopChromeWebUI());
  EXPECT_FALSE(
      static_cast<RenderProcessHostImpl*>(process_b)->IsForTopChromeWebUI());

  process_a->Cleanup();
  process_b->Cleanup();

  // Flush the process launcher threads to ensure any tasks that might access
  // `content_browser_client` are completed before it goes out of scope, as
  // those threads might read state from it after it's destroyed.
  // This is important to prevent data races in TSan.
  base::WaitableEvent done(base::WaitableEvent::ResetPolicy::MANUAL,
                           base::WaitableEvent::InitialState::NOT_SIGNALED);
  content::GetProcessLauncherTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce([](base::WaitableEvent* event) { event->Signal(); },
                     base::Unretained(&done)));
  ASSERT_TRUE(done.TimedWait(TestTimeouts::action_timeout()));
}

IN_PROC_BROWSER_TEST_P(RenderProcessHostTest, RendererCheckIsTest) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();

  mojo::Remote<mojom::TestService> service;
  rph->BindReceiver(service.BindNewPipeAndPassReceiver());

  base::test::TestFuture<bool> future;
  service->VerifyCheckIsTest(future.GetCallback());
  EXPECT_TRUE(future.Get());
}

IN_PROC_BROWSER_TEST_F(DiscardFrameBrowserTest,
                       DiscardSharedProcessFastShutdown) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL test_url(embedded_test_server()->GetURL("a.com", "/simple_page.html"));

  // Navigate the first shell
  EXPECT_TRUE(NavigateToURL(shell(), test_url));

  // Create a second shell in the same site instance
  scoped_refptr<SiteInstance> site_instance =
      shell()->web_contents()->GetSiteInstance();
  Shell* shell2 =
      Shell::CreateNewWindow(shell()->web_contents()->GetBrowserContext(),
                             test_url, site_instance, gfx::Size());
  EXPECT_TRUE(NavigateToURL(shell2, test_url));

  RenderProcessHost* process =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  EXPECT_EQ(process,
            shell2->web_contents()->GetPrimaryMainFrame()->GetProcess());

  RenderProcessHostWatcher watcher(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);

  // Discard the first page - process should stay alive
  base::RunLoop run_loop;
  shell()->web_contents()->Discard(base::BindLambdaForTesting([&]() {
    EXPECT_TRUE(process->IsInitializedAndNotDead());
    run_loop.Quit();
  }));
  run_loop.Run();

  // Discard the second page - process should exit
  shell2->web_contents()->Discard(base::NullCallback());
  watcher.Wait();
  EXPECT_FALSE(process->IsInitializedAndNotDead());
}

IN_PROC_BROWSER_TEST_F(RenderProcessHostTestBase, StartupTimings) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  EXPECT_TRUE(NavigateToURL(shell(), test_url));
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  if (!rph->IsReady()) {
    RenderProcessHostWatcher ready_watcher(
        rph, RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
    ASSERT_TRUE(ready_watcher.Wait());
  }

  const RenderProcessHost::StartupTimings& timings = rph->GetStartupTimings();
  ASSERT_FALSE(timings.init_start.is_null());
  ASSERT_FALSE(timings.launch_begin.is_null());
  ASSERT_FALSE(timings.launch_complete.is_null());
  ASSERT_FALSE(rph->GetProcessLaunchedTime().is_null());

  EXPECT_LE(timings.init_start, timings.launch_begin);
  EXPECT_LE(timings.launch_begin, timings.launch_complete);
  EXPECT_LE(timings.launch_complete, rph->GetProcessLaunchedTime());

  if (!RenderProcessHost::run_renderer_in_process()) {
    const base::TimeTicks first_launched_time = rph->GetProcessLaunchedTime();

    RenderProcessHostWatcher exit_watcher(
        rph, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
    ASSERT_TRUE(rph->Shutdown(0));
    exit_watcher.Wait();
    ASSERT_FALSE(rph->IsInitializedAndNotDead());

    ASSERT_TRUE(rph->Init());
    EXPECT_TRUE(rph->GetProcessLaunchedTime().is_null());
    const RenderProcessHost::StartupTimings& pending_timings =
        rph->GetStartupTimings();
    EXPECT_FALSE(pending_timings.init_start.is_null());
    EXPECT_GE(pending_timings.init_start, first_launched_time);
    EXPECT_TRUE(pending_timings.launch_begin.is_null());
    EXPECT_TRUE(pending_timings.launch_complete.is_null());

    if (!rph->IsReady()) {
      RenderProcessHostWatcher respawn_ready_watcher(
          rph, RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
      ASSERT_TRUE(respawn_ready_watcher.Wait());
    }

    const RenderProcessHost::StartupTimings& respawn_timings =
        rph->GetStartupTimings();
    ASSERT_FALSE(respawn_timings.launch_begin.is_null());
    ASSERT_FALSE(respawn_timings.launch_complete.is_null());
    ASSERT_FALSE(rph->GetProcessLaunchedTime().is_null());
    EXPECT_LE(respawn_timings.init_start, respawn_timings.launch_begin);
    EXPECT_LE(respawn_timings.launch_begin, respawn_timings.launch_complete);
    EXPECT_LE(respawn_timings.launch_complete, rph->GetProcessLaunchedTime());
  }
}

IN_PROC_BROWSER_TEST_F(RenderProcessHostTestBase,
                       BindCacheStorageOpaqueStorageKeyDropped) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/simple_page.html")));

  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(rph);

  mojo::Remote<blink::mojom::CacheStorage> cache_storage;
  const storage::BucketLocator opaque_bucket =
      storage::BucketLocator::ForDefaultBucket(
          blink::StorageKey::CreateFirstParty(url::Origin()));
  rph->BindCacheStorage(network::CrossOriginEmbedderPolicy(),
                        /*coep_reporter_remote=*/mojo::NullRemote(),
                        network::DocumentIsolationPolicy(),
                        /*dip_reporter_remote=*/mojo::NullRemote(),
                        opaque_bucket,
                        cache_storage.BindNewPipeAndPassReceiver());
  cache_storage.FlushForTesting();
  EXPECT_FALSE(cache_storage.is_connected());
}

IN_PROC_BROWSER_TEST_F(RenderProcessHostTestBase,
                       StorageServicesRejectOpaqueStorageKey) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/simple_page.html")));

  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(rph);

  const blink::StorageKey opaque_key =
      blink::StorageKey::CreateFirstParty(url::Origin());

  mojo::Remote<blink::mojom::FileSystemManager> fs_manager;
  rph->BindFileSystemManager(opaque_key,
                             fs_manager.BindNewPipeAndPassReceiver());
  base::test::TestFuture<const std::string&, const GURL&, base::File::Error>
      fs_open_future;
  fs_manager->Open(blink::mojom::FileSystemType::kTemporary,
                   fs_open_future.GetCallback());
  EXPECT_EQ(fs_open_future.Get<2>(), base::File::FILE_ERROR_SECURITY);
  EXPECT_TRUE(fs_manager.is_connected());

  mojo::Remote<blink::mojom::QuotaManagerHost> quota_manager_host;
  rph->BindQuotaManagerHost(opaque_key,
                            quota_manager_host.BindNewPipeAndPassReceiver());
  quota_manager_host.FlushForTesting();
  EXPECT_FALSE(quota_manager_host.is_connected());

  mojo::Remote<blink::mojom::LockManager> lock_manager;
  rph->CreateLockManager(opaque_key, lock_manager.BindNewPipeAndPassReceiver());
  lock_manager.FlushForTesting();
  EXPECT_FALSE(lock_manager.is_connected());

  // Verify opaque-origin frames also drop `LockManager` and
  // `QuotaManagerHost` receivers and fail `FileSystemManager::Open()` without
  // serializing an opaque `StorageKey` in `QuotaDatabase`.
  ASSERT_TRUE(NavigateToURL(shell(), GURL("data:text/html,opaque")));
  auto* rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(rfh->GetStorageKey().origin().opaque());
  blink::mojom::BrowserInterfaceBroker* broker =
      rfh->browser_interface_broker_receiver_for_testing()
          .internal_state()
          ->impl();
  ASSERT_TRUE(broker);

  mojo::Remote<blink::mojom::LockManager> frame_lock_manager;
  broker->GetInterface(frame_lock_manager.BindNewPipeAndPassReceiver());
  frame_lock_manager.FlushForTesting();
  EXPECT_FALSE(frame_lock_manager.is_connected());

  mojo::Remote<blink::mojom::FileSystemManager> frame_fs_manager;
  broker->GetInterface(frame_fs_manager.BindNewPipeAndPassReceiver());
  base::test::TestFuture<const std::string&, const GURL&, base::File::Error>
      frame_fs_open_future;
  frame_fs_manager->Open(blink::mojom::FileSystemType::kTemporary,
                         frame_fs_open_future.GetCallback());
  EXPECT_EQ(frame_fs_open_future.Get<2>(), base::File::FILE_ERROR_SECURITY);
  EXPECT_TRUE(frame_fs_manager.is_connected());

  mojo::Remote<blink::mojom::QuotaManagerHost> frame_quota_manager_host;
  broker->GetInterface(frame_quota_manager_host.BindNewPipeAndPassReceiver());
  frame_quota_manager_host.FlushForTesting();
  EXPECT_FALSE(frame_quota_manager_host.is_connected());
}

#if BUILDFLAG(IS_WIN)
class RenderProcessHostPrefetchTypeBrowserTest
    : public RenderProcessHostTestBase {
 public:
  void SetUpOnMainThread() override {
    RenderProcessHostTestBase::SetUpOnMainThread();
    browser_client_.emplace();
  }

 protected:
  PrefetchTypeRecordingContentBrowserClient& browser_client() {
    return *browser_client_;
  }

 private:
  std::optional<PrefetchTypeRecordingContentBrowserClient> browser_client_;
};

// Verifies that `GetRendererSubprocessType()` is called after
// `AppendExtraCommandLineSwitches()` and defaults to `kRenderer`.
IN_PROC_BROWSER_TEST_F(RenderProcessHostPrefetchTypeBrowserTest,
                       DefaultTypeAndOrdering) {
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(rph);

  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  AppendRendererCommandLine(*rph, cmd_line);

  EXPECT_EQ(browser_client().saw_extra_switch(), true);
  EXPECT_EQ(browser_client().base_default_type(),
            app_launch_prefetch::SubprocessType::kRenderer);
  EXPECT_THAT(cmd_line.GetArgs(),
              Contains(app_launch_prefetch::GetPrefetchSwitch(
                  app_launch_prefetch::SubprocessType::kRenderer)));
}

// Verifies that an embedder override of `GetRendererSubprocessType()` controls
// the `/prefetch` argument appended to the renderer command line.
IN_PROC_BROWSER_TEST_F(RenderProcessHostPrefetchTypeBrowserTest,
                       CustomOverrideAppendsPrefetchSwitch) {
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(rph);

  browser_client().set_override_type(
      app_launch_prefetch::SubprocessType::kRendererChildModule);

  base::CommandLine cmd_line(base::CommandLine::NO_PROGRAM);
  AppendRendererCommandLine(*rph, cmd_line);

  EXPECT_THAT(cmd_line.GetArgs(),
              Contains(app_launch_prefetch::GetPrefetchSwitch(
                  app_launch_prefetch::SubprocessType::kRendererChildModule)));
  EXPECT_THAT(cmd_line.GetArgs(),
              Not(Contains(app_launch_prefetch::GetPrefetchSwitch(
                  app_launch_prefetch::SubprocessType::kRenderer))));
}
#endif  // BUILDFLAG(IS_WIN)

namespace {

// Helper for https://crbug.com/589891956 that mimics `SadTabHelper` in the
// //chrome/ layer: in production Chrome, `SadTabHelper::RenderViewReady()`
// tears down `SadTabController`, which detaches the crashed overlay view and
// makes the `WebContents` visible, synchronously triggering
// `NavigationControllerImpl::LoadIfNecessary()` and an early swap of the
// non-live `RenderFrameHost`. Because `content_shell` has no `SadTabHelper`,
// this observer reproduces that realistic browser behavior in //content/ by
// navigating `shell` cross-site inside `WebContentsObserver::RenderViewReady()`
// (invoked from `RenderProcessHostIsReadyObserver::CallTask()`), triggering
// synchronous `RenderProcessHost::Cleanup()` of `target_process`.
class EarlySwapOnRenderViewReadyObserver : public WebContentsObserver,
                                           public RenderProcessHostObserver {
 public:
  EarlySwapOnRenderViewReadyObserver(Shell* shell,
                                     RenderProcessHost* target_process,
                                     const GURL& swap_url)
      : WebContentsObserver(shell->web_contents()),
        shell_(shell),
        target_process_(target_process),
        swap_url_(swap_url) {}

  [[nodiscard]] bool Wait() { return future_.Wait(); }
  bool host_destroyed_synchronously() const {
    return host_destroyed_synchronously_;
  }

  // WebContentsObserver:
  void RenderViewReady() override {
    Observe(nullptr);
    rph_observation_.Observe(target_process_);
    target_process_ = nullptr;
    shell_->LoadURL(swap_url_);
    host_destroyed_synchronously_ = host_destroyed_;
    rph_observation_.Reset();
    future_.SetValue();
  }

  // RenderProcessHostObserver:
  void RenderProcessHostDestroyed(RenderProcessHost* host) override {
    host_destroyed_ = true;
    rph_observation_.Reset();
  }

 private:
  raw_ptr<Shell> shell_;
  raw_ptr<RenderProcessHost> target_process_;
  const GURL swap_url_;
  base::ScopedObservation<RenderProcessHost, RenderProcessHostObserver>
      rph_observation_{this};
  bool host_destroyed_ = false;
  bool host_destroyed_synchronously_ = false;
  base::test::TestFuture<void> future_;
};

}  // namespace

// Regression test for https://crbug.com/589891956: verify that if
// `WebContentsObserver::RenderViewReady()` triggers an early swap of a non-live
// main frame that removes the last route on its `RenderProcessHost` (running
// `RenderProcessHostImpl::Cleanup()` and `RenderProcessHostDestroyed()`
// synchronously inside `RenderProcessHostIsReadyObserver::CallTask()`),
// `RenderProcessHostIsReadyObserver` does not use-after-free or double-delete
// itself when `CallTask()` unwinds.
// TODO(https://crbug.com/592434803): Remove this test once both
// `kSkipEarlyCommitPendingForCrashedFrame` and posting the crashed-tab reload
// on visibility change (https://crbug.com/592511776) ship.
IN_PROC_BROWSER_TEST_F(RenderProcessHostTestBase,
                       EarlySwapCrashedFrameInRenderViewReady) {
  if (ShouldSkipEarlyCommitPendingForCrashedFrame()) {
    return;
  }

  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());
  EXPECT_TRUE(embedded_test_server()->Start());

  const GURL url_a =
      embedded_test_server()->GetURL("a.com", "/page_with_blank_iframe.html");
  const GURL url_b = embedded_test_server()->GetURL("b.com", "/title1.html");
  const GURL url_c = embedded_test_server()->GetURL("c.com", "/title1.html");

  // 1. Navigate `shell()` to a.com (which also has a same-process child frame)
  // and open a related popup on b.com.
  EXPECT_TRUE(NavigateToURL(shell(), url_a));
  ShellAddedObserver shell_added_observer;
  EXPECT_TRUE(ExecJs(shell(), JsReplace("window.open($1, 'popup')", url_b)));
  Shell* popup = shell_added_observer.GetShell();
  ASSERT_TRUE(popup);
  EXPECT_TRUE(WaitForLoadStop(popup->web_contents()));

  // 2. Shut down b.com's renderer process so `popup`'s main frame becomes
  // non-live (`must_be_replaced_for_crash()`).
  RenderProcessHost* process_b =
      popup->web_contents()->GetPrimaryMainFrame()->GetProcess();
  EXPECT_TRUE(
      process_b->FastShutdownIfPossible(0, /*skip_unload_handlers=*/true));
  EXPECT_FALSE(
      popup->web_contents()->GetPrimaryMainFrame()->IsRenderFrameLive());

  // 3. Start navigating `popup` cross-site to c.com without a warm spare
  // renderer. Because `popup`'s main frame is non-live, c.com's RenderFrameHost
  // and RenderViewHost swap in immediately and register a
  // `RenderProcessHostIsReadyObserver` via `PostRenderViewReady()` while
  // `process_c` is still launching (`!IsReady()`). Shut down `process_c`
  // immediately before its channel connects so `RenderProcessReady()` does not
  // fire yet and the observer remains registered on `process_c`, while
  // `popup`'s main frame on c.com becomes non-live.
  SpareRenderProcessHostManager::Get().CleanupSparesForTesting();
  popup->LoadURL(url_c);
  RenderProcessHost* process_c =
      popup->web_contents()->GetPrimaryMainFrame()->GetProcess();
  EXPECT_NE(process_b, process_c);
  EXPECT_FALSE(process_c->IsReady());
  EXPECT_TRUE(
      process_c->FastShutdownIfPossible(0, /*skip_unload_handlers=*/true));
  popup->Stop();
  EXPECT_FALSE(
      popup->web_contents()->GetPrimaryMainFrame()->IsRenderFrameLive());

  // 4. Change `popup`'s opener to `shell()`'s child frame via `window.open('',
  // 'popup')`. Updating opener proxies in c.com's SiteInstanceGroup launches a
  // new renderer process for `process_c` while `popup`'s main frame on c.com
  // stays non-live. When `process_c` becomes ready, the waiting
  // `RenderProcessHostIsReadyObserver` invokes `RenderViewReady()`, where
  // `observer` navigates `popup` back to b.com, early-swapping out the dead
  // c.com frame and synchronously running `process_c->Cleanup()`.
  EarlySwapOnRenderViewReadyObserver observer(popup, process_c, url_b);
  RenderFrameHost* child_frame =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);
  EXPECT_TRUE(ExecJs(child_frame, "window.open('', 'popup')"));

  EXPECT_TRUE(observer.Wait());
  EXPECT_TRUE(observer.host_destroyed_synchronously());
  EXPECT_TRUE(WaitForLoadStop(popup->web_contents()));
}

IN_PROC_BROWSER_TEST_F(RenderProcessHostTestBase,
                       BlockedHandleResetOnProcessDiedAndReuse) {
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL test_url = embedded_test_server()->GetURL("/simple_page.html");
  ASSERT_TRUE(NavigateToURL(shell(), test_url));
  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();

  host_destructions_ = 0;
  process_exits_ = 0;

  std::vector<bool> block_states;
  base::CallbackListSubscription subscription =
      rph->RegisterBlockStateChangedCallback(
          base::BindRepeating([](std::vector<bool>* states,
                                 bool blocked) { states->push_back(blocked); },
                              &block_states));

  base::ScopedClosureRunner stale_handle = rph->CreateBlockedHandle();
  EXPECT_TRUE(rph->IsBlocked());
  EXPECT_EQ(block_states, std::vector<bool>({true}));

  // Crash the renderer process while the blocked handle is still live.
  mojo::Remote<mojom::TestService> service;
  rph->BindReceiver(service.BindNewPipeAndPassReceiver());
  base::RunLoop run_loop;
  SetProcessExitCallback(rph, run_loop.QuitClosure());
  {
    ScopedAllowRendererCrashes scoped_allow_renderer_crashes(rph);
    service->DoSomething(base::DoNothing());
    run_loop.Run();
  }

  EXPECT_EQ(1, process_exits_);
  EXPECT_EQ(0, host_destructions_);
  EXPECT_FALSE(rph->IsBlocked());
  EXPECT_EQ(block_states, (std::vector<bool>{true, false}));

  // Reload to reuse `rph` and drop the pre-crash handle. The process must
  // remain unblocked and overlapping fresh handles must keep it blocked until
  // both are released (even out of order).
  ASSERT_TRUE(NavigateToURL(shell(), test_url));
  EXPECT_EQ(rph, shell()->web_contents()->GetPrimaryMainFrame()->GetProcess());
  stale_handle.RunAndReset();
  EXPECT_FALSE(rph->IsBlocked());
  EXPECT_EQ(block_states, (std::vector<bool>{true, false}));

  base::ScopedClosureRunner fresh_handle1 = rph->CreateBlockedHandle();
  EXPECT_TRUE(rph->IsBlocked());
  EXPECT_EQ(block_states, (std::vector<bool>{true, false, true}));

  base::ScopedClosureRunner fresh_handle2 = rph->CreateBlockedHandle();
  EXPECT_TRUE(rph->IsBlocked());
  EXPECT_EQ(block_states, (std::vector<bool>{true, false, true}));

  fresh_handle1.RunAndReset();
  EXPECT_TRUE(rph->IsBlocked());
  EXPECT_EQ(block_states, (std::vector<bool>{true, false, true}));

  fresh_handle2.RunAndReset();
  EXPECT_FALSE(rph->IsBlocked());
  EXPECT_EQ(block_states, (std::vector<bool>{true, false, true, false}));
}

IN_PROC_BROWSER_TEST_F(RenderProcessHostTestBase,
                       BindUkmRecorderFactoryOffTheRecord) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL test_url = embedded_test_server()->GetURL("/simple_page.html");

  ASSERT_TRUE(NavigateToURL(shell(), test_url));
  RenderProcessHost* regular_rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(regular_rph);
  ASSERT_FALSE(regular_rph->GetBrowserContext()->IsOffTheRecord());
  EXPECT_TRUE(CanBindUkmRecorderFactory(regular_rph));
  EXPECT_TRUE(regular_rph->IsInitializedAndNotDead());

  Shell* otr_shell = CreateOffTheRecordBrowser();
  ASSERT_TRUE(NavigateToURL(otr_shell, test_url));
  RenderProcessHost* otr_rph =
      otr_shell->web_contents()->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(otr_rph);
  EXPECT_NE(regular_rph, otr_rph);
  ASSERT_TRUE(otr_rph->GetBrowserContext()->IsOffTheRecord());
  EXPECT_FALSE(CanBindUkmRecorderFactory(otr_rph));
  EXPECT_TRUE(otr_rph->IsInitializedAndNotDead());
}

}  // namespace content
