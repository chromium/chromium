// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "content/browser/bad_message.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/common/features.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "media/midi/midi_service.mojom.h"
#include "mojo/public/cpp/bindings/binder_map.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom-test-utils.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "media/midi/midi_manager_android.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace content {

namespace {

class MidiBrowserTest : public ContentBrowserTest {
 public:
  MidiBrowserTest()
      : https_test_server_(std::make_unique<net::EmbeddedTestServer>(
            net::EmbeddedTestServer::TYPE_HTTPS)) {}
  ~MidiBrowserTest() override = default;

  void SetUp() override {
    feature_list_.InitAndDisableFeature(blink::features::kBlockMidiByDefault);
    ContentBrowserTest::SetUp();
  }

  void NavigateAndCheckResult(const std::string& path) {
#if BUILDFLAG(IS_ANDROID)
    if (!midi::HasSystemFeatureMidiForTesting()) {
      GTEST_SKIP() << "MIDI service is not available on this device.";
    }
#endif  // BUILDFLAG(IS_ANDROID)

    const std::u16string expected = u"pass";
    content::TitleWatcher watcher(shell()->web_contents(), expected);
    const std::u16string failed = u"fail";
    watcher.AlsoWaitForTitle(failed);

    EXPECT_TRUE(NavigateToURL(shell(), https_test_server_->GetURL(path)));

    const std::u16string result = watcher.WaitAndGetTitle();
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    // Try does not allow accessing /dev/snd/seq, and it results in a platform
    // specific initialization error. See http://crbug.com/371230.
    // Also, Chromecast does not support the feature and results in
    // NotSupportedError.
    EXPECT_TRUE(result == failed || result == expected);
    if (result == failed) {
      std::string error_message =
          EvalJs(shell(), "error_message").ExtractString();
      EXPECT_TRUE("Platform dependent initialization failed." ==
                      error_message ||
                  "The implementation did not support the requested type of "
                  "object or operation." == error_message);
    }
#else
    EXPECT_EQ(expected, result);
#endif
  }

 private:
  void SetUpOnMainThread() override {
    https_test_server_->ServeFilesFromSourceDirectory(GetTestDataFilePath());
    ASSERT_TRUE(https_test_server_->Start());
  }

  std::unique_ptr<net::EmbeddedTestServer> https_test_server_;
  base::test::ScopedFeatureList feature_list_;
};

class MidiBrowserTestBlockMidiByDefault : public ContentBrowserTest {
 public:
  MidiBrowserTestBlockMidiByDefault()
      : https_test_server_(std::make_unique<net::EmbeddedTestServer>(
            net::EmbeddedTestServer::TYPE_HTTPS)) {}
  ~MidiBrowserTestBlockMidiByDefault() override = default;

  void SetUp() override {
    feature_list_.InitAndEnableFeature(blink::features::kBlockMidiByDefault);
    ContentBrowserTest::SetUp();
  }

  void NavigateAndCheckResult(const std::string& path) {
    const std::u16string expected = u"fail";
    content::TitleWatcher watcher(shell()->web_contents(), expected);
    const std::u16string failed = u"pass";
    watcher.AlsoWaitForTitle(failed);

    EXPECT_TRUE(NavigateToURL(shell(), https_test_server_->GetURL(path)));

    const std::u16string result = watcher.WaitAndGetTitle();
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    // Try does not allow accessing /dev/snd/seq, and it results in a platform
    // specific initialization error. See http://crbug.com/371230.
    // Also, Chromecast does not support the feature and results in
    // NotSupportedError.
    EXPECT_TRUE(result == failed || result == expected);
    if (result == failed) {
      std::string error_message =
          EvalJs(shell(), "error_message").ExtractString();
      EXPECT_TRUE("Platform dependent initialization failed." ==
                      error_message ||
                  "The implementation did not support the requested type of "
                  "object or operation." == error_message);
    }
#else
    EXPECT_EQ(expected, result);
#endif
  }

 private:
  void SetUpOnMainThread() override {
    https_test_server_->ServeFilesFromSourceDirectory(GetTestDataFilePath());
    ASSERT_TRUE(https_test_server_->Start());
  }

  std::unique_ptr<net::EmbeddedTestServer> https_test_server_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(MidiBrowserTest, RequestMIDIAccess) {
  NavigateAndCheckResult("/midi/request_midi_access.html");
}

IN_PROC_BROWSER_TEST_F(MidiBrowserTestBlockMidiByDefault, RequestMIDIAccess) {
  NavigateAndCheckResult("/midi/request_midi_access.html");
}

IN_PROC_BROWSER_TEST_F(MidiBrowserTest, SubscribeAll) {
  NavigateAndCheckResult("/midi/subscribe_all.html");
}

IN_PROC_BROWSER_TEST_F(MidiBrowserTestBlockMidiByDefault, SubscribeAll) {
  NavigateAndCheckResult("/midi/subscribe_all.html");
}

class MidiBrowserTestWithPermissionOverride : public ContentBrowserTest {
 public:
  MidiBrowserTestWithPermissionOverride() {
    feature_list_.InitAndEnableFeature(blink::features::kBlockMidiByDefault);
  }
  ~MidiBrowserTestWithPermissionOverride() override = default;

 protected:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  void GrantMidiPermissions(const url::Origin& requesting_origin,
                            const url::Origin& embedding_origin) {
    PermissionControllerImpl::FromBrowserContext(
        shell()->web_contents()->GetBrowserContext())
        ->GrantPermissionOverrides(
            requesting_origin, embedding_origin,
            {blink::PermissionType::MIDI, blink::PermissionType::MIDI_SYSEX},
            base::DoNothing());
  }

  mojo::Remote<midi::mojom::MidiSessionProvider> RequestMidiSessionProvider(
      RenderFrameHostImpl* rfh) {
    mojo::Remote<midi::mojom::MidiSessionProvider> provider;
    rfh->browser_interface_broker_receiver_for_testing()
        .internal_state()
        ->impl()
        ->GetInterface(provider.BindNewPipeAndPassReceiver());
    return provider;
  }

  // Returns a cross-origin iframe that the "midi" policy is not delegated to.
  RenderFrameHostImpl* NavigateToCrossOriginIframe() {
    GrantMidiPermissions(embedded_https_test_server().GetOrigin("b.com"),
                         embedded_https_test_server().GetOrigin("a.com"));
    if (!NavigateToURL(shell(),
                       embedded_https_test_server().GetURL(
                           "a.com", "/cross_site_iframe_factory.html?a(b)"))) {
      return nullptr;
    }
    auto* child = static_cast<RenderFrameHostImpl*>(
        ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0));
    return child && !child->IsFeatureEnabled(
                        network::mojom::PermissionsPolicyFeature::kMidiFeature)
               ? child
               : nullptr;
  }

  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(MidiBrowserTestWithPermissionOverride,
                       RequestMIDIAccessWithSysexOverride) {
#if BUILDFLAG(IS_ANDROID)
  if (!midi::HasSystemFeatureMidiForTesting()) {
    GTEST_SKIP() << "MIDI service is not available on this device.";
  }
#endif  // BUILDFLAG(IS_ANDROID)

  url::Origin origin =
      url::Origin::Create(embedded_https_test_server().GetURL("/"));

  PermissionControllerImpl* permission_controller =
      PermissionControllerImpl::FromBrowserContext(
          shell()->web_contents()->GetBrowserContext());

  permission_controller->SetPermissionOverride(
      origin, origin, blink::PermissionType::MIDI,
      blink::mojom::PermissionStatus::GRANTED, base::DoNothing());
  permission_controller->SetPermissionOverride(
      origin, origin, blink::PermissionType::MIDI_SYSEX,
      blink::mojom::PermissionStatus::GRANTED, base::DoNothing());

  const std::u16string expected = u"pass";
  content::TitleWatcher watcher(shell()->web_contents(), expected);
  const std::u16string failed = u"fail";
  watcher.AlsoWaitForTitle(failed);

  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                 "/midi/request_midi_sysex_access.html")));

  const std::u16string result = watcher.WaitAndGetTitle();
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_TRUE(result == failed || result == expected);
  if (result == failed) {
    std::string error_message =
        EvalJs(shell(), "error_message").ExtractString();
    EXPECT_TRUE("Platform dependent initialization failed." ==
                    error_message ||
                "The implementation did not support the requested type of "
                "object or operation." == error_message);
  }
#else
  EXPECT_EQ(expected, result);
#endif

  RenderProcessHost* rph =
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess();
  EXPECT_TRUE(
      ChildProcessSecurityPolicyImpl::GetInstance()->CanSendMidiSysExMessage(
          rph->GetID()));
}

IN_PROC_BROWSER_TEST_F(MidiBrowserTestWithPermissionOverride,
                       BindMidiSessionProviderAllowedByPermissionsPolicy) {
  const url::Origin origin = embedded_https_test_server().GetOrigin();
  GrantMidiPermissions(origin, origin);
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("/title1.html")));
  auto* rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(rfh->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kMidiFeature));
  mojo::Remote<midi::mojom::MidiSessionProvider> provider =
      RequestMidiSessionProvider(rfh);
  provider.FlushForTesting();
  EXPECT_TRUE(provider.is_connected());

  auto* cpsp = ChildProcessSecurityPolicyImpl::GetInstance();
  EXPECT_TRUE(cpsp->CanSendMidiMessage(rfh->GetProcess()->GetID()));
  EXPECT_TRUE(cpsp->CanSendMidiSysExMessage(rfh->GetProcess()->GetID()));
}

IN_PROC_BROWSER_TEST_F(MidiBrowserTestWithPermissionOverride,
                       BindMidiSessionProviderBlockedInCrossOriginIframe) {
  RenderFrameHostImpl* child = NavigateToCrossOriginIframe();
  ASSERT_TRUE(child);
  RenderProcessHostBadIpcMessageWaiter bad_message_waiter(child->GetProcess());
  mojo::Remote<midi::mojom::MidiSessionProvider> provider =
      RequestMidiSessionProvider(child);

  auto* cpsp = ChildProcessSecurityPolicyImpl::GetInstance();
  EXPECT_FALSE(cpsp->CanSendMidiMessage(child->GetProcess()->GetID()));
  EXPECT_FALSE(cpsp->CanSendMidiSysExMessage(child->GetProcess()->GetID()));
  EXPECT_EQ(bad_message::
                BIBI_BIND_MIDI_SESSION_PROVIDER_BLOCKED_BY_PERMISSIONS_POLICY,
            bad_message_waiter.Wait());
  provider.FlushForTesting();
  EXPECT_FALSE(provider.is_connected());
}

// Holds the reply to a subframe's PermissionService request.
class DeferredPermissionBrowserClient
    : public ContentBrowserTestContentBrowserClient,
      public blink::mojom::PermissionServiceInterceptorForTesting {
 public:
  void RegisterBrowserInterfaceBindersForFrame(
      RenderFrameHost* render_frame_host,
      mojo::BinderMapWithContext<RenderFrameHost*>* map) override {
    ContentBrowserTestContentBrowserClient::
        RegisterBrowserInterfaceBindersForFrame(render_frame_host, map);
    if (render_frame_host->GetParent()) {
      map->Add<blink::mojom::PermissionService>(base::BindRepeating(
          &DeferredPermissionBrowserClient::Bind, weak_factory_.GetWeakPtr()));
    }
  }

  blink::mojom::PermissionService* GetForwardingInterface() override {
    NOTREACHED();
  }

  void RequestPermission(blink::mojom::PermissionDescriptorPtr permission,
                         RequestPermissionCallback callback) override {
    pending_reply_.SetValue(std::move(callback));
  }

  base::test::TestFuture<RequestPermissionCallback>& pending_reply() {
    return pending_reply_;
  }

 private:
  void Bind(RenderFrameHost* render_frame_host,
            mojo::PendingReceiver<blink::mojom::PermissionService> receiver) {
    receiver_.reset();
    receiver_.Bind(std::move(receiver));
  }

  base::test::TestFuture<RequestPermissionCallback> pending_reply_;
  mojo::Receiver<blink::mojom::PermissionService> receiver_{this};
  base::WeakPtrFactory<DeferredPermissionBrowserClient> weak_factory_{this};
};

IN_PROC_BROWSER_TEST_F(
    MidiBrowserTestWithPermissionOverride,
    RequestMIDIAccessOnInitialEmptyDocumentBeforePermissionsPolicyCommit) {
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.com", "/title1.html")));
  DeferredPermissionBrowserClient browser_client;
  const GURL no_midi_url = embedded_https_test_server().GetURL(
      "a.com", "/set-header?Permissions-Policy: midi%3D()");
  TestNavigationManager navigation(shell()->web_contents(), no_midi_url);
  base::HistogramTester histogram_tester;
  RenderFrameHost* main_frame = shell()->web_contents()->GetPrimaryMainFrame();

  ExecuteScriptAsync(main_frame, JsReplace(R"(
      const f = document.createElement('iframe');
      f.src = $1;
      document.body.appendChild(f);
      window.midi = f.contentWindow.navigator.requestMIDIAccess().then(
          () => 'resolved', e => e.name);
  )",
                                           no_midi_url));
  ASSERT_TRUE(browser_client.pending_reply().Wait());
  ASSERT_TRUE(navigation.WaitForNavigationFinished());
  RenderFrameHost* child = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child);
  ASSERT_FALSE(child->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kMidiFeature));

  // Reply after the replacement document has committed with "midi" disabled.
  browser_client.pending_reply().Take().Run(
      blink::mojom::PermissionStatusWithDetails::New(
          blink::mojom::PermissionStatus::GRANTED, nullptr));
  EXPECT_EQ("SecurityError", EvalJs(main_frame, "window.midi"));
  EXPECT_TRUE(main_frame->IsRenderFrameLive());
  histogram_tester.ExpectBucketCount(
      "Stability.BadMessageTerminated.Content",
      bad_message::
          BIBI_BIND_MIDI_SESSION_PROVIDER_BLOCKED_BY_PERMISSIONS_POLICY,
      0);
}

class MidiBrowserTestWithBadMessageDisabled
    : public MidiBrowserTestWithPermissionOverride {
 public:
  MidiBrowserTestWithBadMessageDisabled() {
    bad_message_feature_.InitAndDisableFeature(
        features::kMidiPermissionsPolicyBadMessage);
  }

 private:
  base::test::ScopedFeatureList bad_message_feature_;
};

IN_PROC_BROWSER_TEST_F(MidiBrowserTestWithBadMessageDisabled,
                       BindMidiSessionProviderBlockedInCrossOriginIframe) {
  RenderFrameHostImpl* child = NavigateToCrossOriginIframe();
  ASSERT_TRUE(child);
  base::HistogramTester histogram_tester;
  mojo::Remote<midi::mojom::MidiSessionProvider> provider =
      RequestMidiSessionProvider(child);
  provider.FlushForTesting();

  EXPECT_FALSE(provider.is_connected());
  auto* cpsp = ChildProcessSecurityPolicyImpl::GetInstance();
  EXPECT_FALSE(cpsp->CanSendMidiMessage(child->GetProcess()->GetID()));
  EXPECT_FALSE(cpsp->CanSendMidiSysExMessage(child->GetProcess()->GetID()));
  EXPECT_TRUE(child->IsRenderFrameLive());
  histogram_tester.ExpectBucketCount(
      "Stability.BadMessageTerminated.Content",
      bad_message::
          BIBI_BIND_MIDI_SESSION_PROVIDER_BLOCKED_BY_PERMISSIONS_POLICY,
      0);
}

}  // namespace

}  // namespace content
