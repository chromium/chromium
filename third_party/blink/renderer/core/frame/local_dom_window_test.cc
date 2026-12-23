/*
 * Copyright (c) 2014, Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/frame/local_dom_window.h"

#include <array>
#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/network/public/cpp/web_sandbox_flags.h"
#include "services/network/public/mojom/cross_origin_opener_policy.mojom-blink.h"
#include "services/network/public/mojom/source_location.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/loader/referrer_utils.h"
#include "third_party/blink/public/common/scheme_registry.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/web/web_window_features.h"
#include "third_party/blink/renderer/bindings/core/v8/isolated_world_csp.h"
#include "third_party/blink/renderer/bindings/core/v8/sanitize_script_errors.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_reporting_observer_callback.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_reporting_observer_options.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/frame/coop_access_violation_report_body.h"
#include "third_party/blink/renderer/core/frame/csp/content_security_policy.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/report.h"
#include "third_party/blink/renderer/core/frame/reporting_observer.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/inspector/console_message_storage.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/script/classic_script.h"
#include "third_party/blink/renderer/core/testing/core_unit_test_helper.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/mock_policy_container_host.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/bindings/dom_wrapper_world.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/scheduler/public/event_loop.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "v8/include/v8.h"

namespace blink {

using network::mojom::ContentSecurityPolicySource;
using network::mojom::ContentSecurityPolicyType;
using network::mojom::WebSandboxFlags;

class LocalDOMWindowTest : public PageTestBase {
 protected:
  void NavigateWithSandbox(
      const KURL& url,
      WebSandboxFlags sandbox_flags = WebSandboxFlags::kAll) {
    auto params = WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
    MockPolicyContainerHost mock_policy_container_host;
    params->policy_container = std::make_unique<blink::WebPolicyContainer>(
        blink::WebPolicyContainerPolicies(),
        mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
    params->policy_container->policies.sandbox_flags = sandbox_flags;
    params->initiator_state_token = InitiatorStateToken();
    if ((params->policy_container->policies.sandbox_flags &
         network::mojom::blink::WebSandboxFlags::kOrigin) !=
        network::mojom::blink::WebSandboxFlags::kNone) {
      params->origin_to_commit =
          SecurityOrigin::Create(url)->DeriveNewOpaqueOrigin();
    }
    GetFrame().Loader().CommitNavigation(std::move(params),
                                         /*extra_data=*/nullptr);
    test::RunPendingTasks();
    ASSERT_EQ(url.GetString(), GetDocument().Url().GetString());
  }
};

TEST_F(LocalDOMWindowTest, referrerPolicyParsing) {
  LocalDOMWindow* window = GetFrame().DomWindow();
  EXPECT_EQ(network::mojom::ReferrerPolicy::kDefault,
            window->GetReferrerPolicy());

  struct TestCase {
    const char* policy;
    network::mojom::ReferrerPolicy expected;
    bool uses_legacy_tokens;
  } tests[] = {
      {"", network::mojom::ReferrerPolicy::kDefault, false},
      // Test that invalid policy values are ignored.
      {"not-a-real-policy", network::mojom::ReferrerPolicy::kDefault, false},
      {"not-a-real-policy,also-not-a-real-policy",
       network::mojom::ReferrerPolicy::kDefault, false},
      {"not-a-real-policy,unsafe-url", network::mojom::ReferrerPolicy::kAlways,
       false},
      {"unsafe-url,not-a-real-policy", network::mojom::ReferrerPolicy::kAlways,
       false},
      // Test parsing each of the policy values.
      {"always", network::mojom::ReferrerPolicy::kAlways, true},
      {"default",
       ReferrerUtils::MojoReferrerPolicyResolveDefault(
           network::mojom::ReferrerPolicy::kDefault),
       true},
      {"never", network::mojom::ReferrerPolicy::kNever, true},
      {"no-referrer", network::mojom::ReferrerPolicy::kNever, false},
      {"no-referrer-when-downgrade",
       network::mojom::ReferrerPolicy::kNoReferrerWhenDowngrade, false},
      {"origin", network::mojom::ReferrerPolicy::kOrigin, false},
      {"origin-when-crossorigin",
       network::mojom::ReferrerPolicy::kOriginWhenCrossOrigin, true},
      {"origin-when-cross-origin",
       network::mojom::ReferrerPolicy::kOriginWhenCrossOrigin, false},
      {"same-origin", network::mojom::ReferrerPolicy::kSameOrigin, false},
      {"strict-origin", network::mojom::ReferrerPolicy::kStrictOrigin, false},
      {"strict-origin-when-cross-origin",
       network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin, false},
      {"unsafe-url", network::mojom::ReferrerPolicy::kAlways},
  };

  for (const auto test : tests) {
    window->SetReferrerPolicy(network::mojom::ReferrerPolicy::kDefault);
    if (test.uses_legacy_tokens) {
      // Legacy tokens are supported only for meta-specified policy.
      window->ParseAndSetReferrerPolicy(test.policy, kPolicySourceHttpHeader);
      EXPECT_EQ(network::mojom::ReferrerPolicy::kDefault,
                window->GetReferrerPolicy());
      window->ParseAndSetReferrerPolicy(test.policy, kPolicySourceMetaTag);
    } else {
      window->ParseAndSetReferrerPolicy(test.policy, kPolicySourceHttpHeader);
    }
    EXPECT_EQ(test.expected, window->GetReferrerPolicy()) << test.policy;
  }
}

TEST_F(LocalDOMWindowTest, referrerPolicyParsingWithCommas) {
  LocalDOMWindow* window = GetFrame().DomWindow();
  EXPECT_EQ(network::mojom::ReferrerPolicy::kDefault,
            window->GetReferrerPolicy());

  struct TestCase {
    const char* policy;
    network::mojom::ReferrerPolicy expected;
  } tests[] = {
      {"same-origin,strict-origin",
       network::mojom::ReferrerPolicy::kStrictOrigin},
      {"same-origin,not-a-real-policy,strict-origin",
       network::mojom::ReferrerPolicy::kStrictOrigin},
      {"strict-origin, same-origin, not-a-real-policy",
       network::mojom::ReferrerPolicy::kSameOrigin},
  };

  for (const auto test : tests) {
    window->SetReferrerPolicy(network::mojom::ReferrerPolicy::kDefault);
    // Policies containing commas are ignored when specified by a Meta element.
    window->ParseAndSetReferrerPolicy(test.policy, kPolicySourceMetaTag);
    EXPECT_EQ(network::mojom::ReferrerPolicy::kDefault,
              window->GetReferrerPolicy());

    // Header-specified policy permits commas and returns the last valid policy.
    window->ParseAndSetReferrerPolicy(test.policy, kPolicySourceHttpHeader);
    EXPECT_EQ(test.expected, window->GetReferrerPolicy()) << test.policy;
  }
}

TEST_F(LocalDOMWindowTest, OutgoingReferrer) {
  NavigateTo(KURL("https://www.example.com/hoge#fuga?piyo"));
  EXPECT_EQ("https://www.example.com/hoge",
            GetFrame().DomWindow()->OutgoingReferrer());
  EXPECT_EQ(KURL("https://www.example.com/hoge"),
            GetFrame().DomWindow()->OutgoingReferrerUrl());
}

TEST_F(LocalDOMWindowTest, OutgoingReferrerWithUniqueOrigin) {
  NavigateWithSandbox(
      KURL("https://www.example.com/hoge#fuga?piyo"),
      ~WebSandboxFlags::kAutomaticFeatures & ~WebSandboxFlags::kScripts);
  EXPECT_TRUE(GetFrame().DomWindow()->GetSecurityOrigin()->IsOpaque());
  EXPECT_EQ(String(), GetFrame().DomWindow()->OutgoingReferrer());
  EXPECT_TRUE(GetFrame().DomWindow()->OutgoingReferrerUrl().IsEmpty());
}

TEST_F(LocalDOMWindowTest, EnforceSandboxFlags) {
  NavigateWithSandbox(KURL("http://example.test/"), ~WebSandboxFlags::kOrigin);
  EXPECT_FALSE(GetFrame().DomWindow()->GetSecurityOrigin()->IsOpaque());
  EXPECT_FALSE(
      GetFrame().DomWindow()->GetSecurityOrigin()->IsPotentiallyTrustworthy());

  NavigateWithSandbox(KURL("http://example.test/"));
  EXPECT_TRUE(GetFrame().DomWindow()->GetSecurityOrigin()->IsOpaque());
  EXPECT_FALSE(
      GetFrame().DomWindow()->GetSecurityOrigin()->IsPotentiallyTrustworthy());

  // A unique origin does not bypass secure context checks unless it
  // is also potentially trustworthy.
  {
    url::ScopedSchemeRegistryForTests scoped_registry;
    url::AddStandardScheme("very-special-scheme", url::SCHEME_WITH_HOST);
    SchemeRegistry::RegisterURLSchemeBypassingSecureContextCheck(
        "very-special-scheme");
    NavigateWithSandbox(KURL("very-special-scheme://example.test"));
    EXPECT_TRUE(GetFrame().DomWindow()->GetSecurityOrigin()->IsOpaque());
    EXPECT_FALSE(GetFrame()
                     .DomWindow()
                     ->GetSecurityOrigin()
                     ->IsPotentiallyTrustworthy());
  }

  {
    url::ScopedSchemeRegistryForTests scoped_registry;
    url::AddStandardScheme("very-special-scheme", url::SCHEME_WITH_HOST);
    url::AddSecureScheme("very-special-scheme");
    NavigateWithSandbox(KURL("very-special-scheme://example.test"));
    EXPECT_TRUE(GetFrame().DomWindow()->GetSecurityOrigin()->IsOpaque());
    EXPECT_TRUE(GetFrame()
                    .DomWindow()
                    ->GetSecurityOrigin()
                    ->IsPotentiallyTrustworthy());

    NavigateWithSandbox(KURL("https://example.test"));
    EXPECT_TRUE(GetFrame().DomWindow()->GetSecurityOrigin()->IsOpaque());
    EXPECT_TRUE(GetFrame()
                    .DomWindow()
                    ->GetSecurityOrigin()
                    ->IsPotentiallyTrustworthy());
  }
}

TEST_F(LocalDOMWindowTest, UserAgent) {
  EXPECT_EQ(GetFrame().DomWindow()->UserAgent(),
            GetFrame().Loader().UserAgent());
}

// Tests ExecutionContext::GetContentSecurityPolicyForCurrentWorld().
TEST_F(PageTestBase, CSPForWorld) {
  using ::testing::ElementsAre;

  // Set a CSP for the main world.
  const char* kMainWorldCSP = "connect-src https://google.com;";
  GetFrame().DomWindow()->GetContentSecurityPolicy()->AddPolicies(
      ParseContentSecurityPolicies(
          kMainWorldCSP, ContentSecurityPolicyType::kEnforce,
          ContentSecurityPolicySource::kHTTP,
          *(GetFrame().DomWindow()->GetSecurityOrigin())));
  const Vector<
      network::mojom::blink::ContentSecurityPolicyPtr>& parsed_main_world_csp =
      GetFrame().DomWindow()->GetContentSecurityPolicy()->GetParsedPolicies();

  LocalFrame* frame = &GetFrame();
  ScriptState* main_world_script_state = ToScriptStateForMainWorld(frame);
  v8::Isolate* isolate = main_world_script_state->GetIsolate();

  constexpr int kIsolatedWorldWithoutCSPId = 1;
  DOMWrapperWorld* world_without_csp =
      DOMWrapperWorld::EnsureIsolatedWorld(isolate, kIsolatedWorldWithoutCSPId);
  ASSERT_TRUE(world_without_csp->IsIsolatedWorld());
  ScriptState* isolated_world_without_csp_script_state =
      ToScriptState(frame, *world_without_csp);

  const char* kIsolatedWorldCSP = "script-src 'none';";
  constexpr int kIsolatedWorldWithCSPId = 2;
  DOMWrapperWorld* world_with_csp =
      DOMWrapperWorld::EnsureIsolatedWorld(isolate, kIsolatedWorldWithCSPId);
  ASSERT_TRUE(world_with_csp->IsIsolatedWorld());
  ScriptState* isolated_world_with_csp_script_state =
      ToScriptState(frame, *world_with_csp);
  IsolatedWorldCSP::Get().SetContentSecurityPolicy(
      kIsolatedWorldWithCSPId, kIsolatedWorldCSP,
      SecurityOrigin::Create(KURL("chrome-extension://123")));

  // Returns the csp headers being used for the current world.
  auto get_csp = [this]()
      -> const Vector<network::mojom::blink::ContentSecurityPolicyPtr>& {
    auto* csp =
        GetFrame().DomWindow()->GetContentSecurityPolicyForCurrentWorld();
    return csp->GetParsedPolicies();
  };

  {
    SCOPED_TRACE("In main world.");
    ScriptState::Scope scope(main_world_script_state);
    EXPECT_EQ(get_csp(), parsed_main_world_csp);
  }

  {
    SCOPED_TRACE("In isolated world without csp.");
    ScriptState::Scope scope(isolated_world_without_csp_script_state);

    // If we are in an isolated world with no CSP defined, we use the main world
    // CSP.
    EXPECT_EQ(get_csp(), parsed_main_world_csp);
  }

  {
    SCOPED_TRACE("In isolated world with csp.");
    ScriptState::Scope scope(isolated_world_with_csp_script_state);
    // We use the isolated world's CSP if it specified one.
    EXPECT_EQ(get_csp()[0]->header->header_value, kIsolatedWorldCSP);
  }
}

TEST_F(LocalDOMWindowTest, ConsoleMessageCategory) {
  auto* unknown_location = CaptureSourceLocation(String(), 0, 0);
  auto* console_message = MakeGarbageCollected<ConsoleMessage>(
      mojom::blink::ConsoleMessageSource::kJavaScript,
      mojom::blink::ConsoleMessageLevel::kError, "Kaboom!", unknown_location);
  console_message->SetCategory(mojom::blink::ConsoleMessageCategory::Cors);
  auto* window = GetFrame().DomWindow();
  window->AddConsoleMessageImpl(console_message, false);
  auto* message_storage = &GetFrame().GetPage()->GetConsoleMessageStorage();
  EXPECT_EQ(1u, message_storage->size());
  for (wtf_size_t i = 0; i < message_storage->size(); ++i) {
    EXPECT_EQ(mojom::blink::ConsoleMessageCategory::Cors,
              *message_storage->at(i)->Category());
  }
}

TEST_F(LocalDOMWindowTest, StorageAccessApiStatus) {
  EXPECT_EQ(GetFrame().DomWindow()->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kNone);
  GetFrame().DomWindow()->SetStorageAccessApiStatus(
      net::StorageAccessApiStatus::kAccessViaAPI);
  EXPECT_EQ(GetFrame().DomWindow()->GetStorageAccessApiStatus(),
            net::StorageAccessApiStatus::kAccessViaAPI);
}

TEST_F(LocalDOMWindowTest, CanExecuteScriptsDuringDetach) {
  GetFrame().Loader().DetachDocument();
  EXPECT_NE(GetFrame().DomWindow(), nullptr);

  // When detach has started and FrameLoader::document_loader_ is nullptr, but
  // the window hasn't been detached from its frame yet, CanExecuteScripts()
  // should return false and not crash.
  // This case is reachable when the only thing blocking a main frame's load
  // event from firing is an iframe's load event, and that iframe is detached,
  // thus unblocking the load event. If the detaching window is accessed inside
  // a load event listener in that case, we may call CanExecuteScripts() in this
  // partially-detached state.
  // See crbug.com/350874762, crbug.com/41482536 and crbug.com/41484859.
  EXPECT_FALSE(
      GetFrame().DomWindow()->CanExecuteScripts(kAboutToExecuteScript));
}

TEST_F(LocalDOMWindowTest, AlwaysOnTopPopup) {
  LocalDOMWindow* window = GetFrame().DomWindow();
  EXPECT_FALSE(window->alwaysOnTopPopup());

  GetFrame().GetPage()->SetAlwaysOnTopPopup(true);
  EXPECT_TRUE(window->alwaysOnTopPopup());

  GetFrame().GetPage()->SetAlwaysOnTopPopup(false);
  EXPECT_FALSE(window->alwaysOnTopPopup());
}

TEST_F(LocalDOMWindowTest, AlwaysOnTopUseCounters) {
  ScopedWindowOpenAlwaysOnTopForTest always_on_top_enabled{true};
  GetFrame().GetSettings()->SetScriptEnabled(true);

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kWindowAlwaysOnTopPopup));
  ClassicScript::CreateUnspecifiedScript("window.alwaysOnTopPopup")
      ->RunScript(GetFrame().DomWindow());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kWindowAlwaysOnTopPopup));

  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kWindowOpenAlwaysOnTop));
  ClassicScript::CreateUnspecifiedScript(
      "window.open('about:blank', '_blank', 'popup,alwaysOnTop=false')")
      ->RunScript(GetFrame().DomWindow());
  EXPECT_FALSE(GetDocument().IsUseCounted(WebFeature::kWindowOpenAlwaysOnTop));

  ClassicScript::CreateUnspecifiedScript(
      "window.open('about:blank', '_blank', 'popup,alwaysOnTop=true')")
      ->RunScript(GetFrame().DomWindow());
  EXPECT_TRUE(GetDocument().IsUseCounted(WebFeature::kWindowOpenAlwaysOnTop));
}

namespace {

class MoveResizeRecordingChromeClient : public EmptyChromeClient {
 public:
  void SetWindowRect(const gfx::Rect& rect, LocalFrame&) override {
    window_rect_ = rect;
    ++set_window_rect_count_;
  }
  void MoveWindowTo(const gfx::Point& origin, LocalFrame&) override {
    window_rect_.set_origin(origin);
    ++move_count_;
  }
  void ResizeWindowTo(const gfx::Size& size, LocalFrame&) override {
    window_rect_.set_size(size);
    ++resize_count_;
  }
  gfx::Rect RootWindowRect(LocalFrame&) override { return window_rect_; }

  const gfx::Rect& window_rect() const { return window_rect_; }
  int move_count() const { return move_count_; }
  int resize_count() const { return resize_count_; }
  int set_window_rect_count() const { return set_window_rect_count_; }

 private:
  gfx::Rect window_rect_{10, 20, 300, 200};
  int move_count_ = 0;
  int resize_count_ = 0;
  int set_window_rect_count_ = 0;
};

class LocalDOMWindowMoveResizeTest : public LocalDOMWindowTest {
 protected:
  void SetUp() override {
    chrome_client_ = MakeGarbageCollected<MoveResizeRecordingChromeClient>();
    SetupPageWithClients(chrome_client_);
  }

  Persistent<MoveResizeRecordingChromeClient> chrome_client_;
};

}  // namespace

TEST_F(LocalDOMWindowMoveResizeTest,
       AlwaysOnTopPopupMoveAndResizeRestrictions) {
  LocalDOMWindow* window = GetFrame().DomWindow();
  GetFrame().GetPage()->SetAlwaysOnTopPopup(true);
  ASSERT_TRUE(window->alwaysOnTopPopup());

  // 1. moveTo() and moveBy() are no-ops without user activation.
  window->moveTo(100, 150);
  window->moveBy(50, 60);
  EXPECT_EQ(gfx::Point(10, 20), chrome_client_->window_rect().origin());
  EXPECT_EQ(0, chrome_client_->move_count());
  EXPECT_EQ(0, chrome_client_->set_window_rect_count());

  // 2. moveTo() and moveBy() remain no-ops even with transient user activation.
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
  ASSERT_TRUE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  window->moveTo(100, 150);
  window->moveBy(50, 60);
  EXPECT_EQ(gfx::Point(10, 20), chrome_client_->window_rect().origin());
  EXPECT_EQ(0, chrome_client_->move_count());
  EXPECT_EQ(0, chrome_client_->set_window_rect_count());

  // Clear transient user activation before testing resize without activation.
  EXPECT_TRUE(LocalFrame::ConsumeTransientUserActivation(&GetFrame()));
  ASSERT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));

  // 3. resizeTo() and resizeBy() throw NotAllowedError without transient user
  // activation.
  {
    DummyExceptionStateForTesting exception_state;
    window->resizeTo(400, 300, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kNotAllowedError,
              exception_state.CodeAs<DOMExceptionCode>());
    EXPECT_EQ(gfx::Size(300, 200), chrome_client_->window_rect().size());
    EXPECT_EQ(0, chrome_client_->resize_count());
  }
  {
    DummyExceptionStateForTesting exception_state;
    window->resizeBy(50, 40, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kNotAllowedError,
              exception_state.CodeAs<DOMExceptionCode>());
    EXPECT_EQ(gfx::Size(300, 200), chrome_client_->window_rect().size());
    EXPECT_EQ(0, chrome_client_->resize_count());
  }

  // 4. resizeTo() succeeds with transient user activation and consumes it.
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
  ASSERT_TRUE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  {
    DummyExceptionStateForTesting exception_state;
    window->resizeTo(400, 300, exception_state);
    EXPECT_FALSE(exception_state.HadException());
    EXPECT_EQ(gfx::Size(400, 300), chrome_client_->window_rect().size());
    EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  }

  // A subsequent resizeTo() without new user activation must fail.
  {
    DummyExceptionStateForTesting exception_state;
    window->resizeTo(500, 400, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(DOMExceptionCode::kNotAllowedError,
              exception_state.CodeAs<DOMExceptionCode>());
    EXPECT_EQ(gfx::Size(400, 300), chrome_client_->window_rect().size());
  }

  // 5. resizeBy() succeeds with transient user activation and consumes it.
  LocalFrame::NotifyUserActivation(
      &GetFrame(), mojom::blink::UserActivationNotificationType::kTest);
  ASSERT_TRUE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  {
    DummyExceptionStateForTesting exception_state;
    window->resizeBy(50, 40, exception_state);
    EXPECT_FALSE(exception_state.HadException());
    EXPECT_EQ(gfx::Size(450, 340), chrome_client_->window_rect().size());
    EXPECT_FALSE(LocalFrame::HasTransientUserActivation(&GetFrame()));
  }
}

TEST_F(LocalDOMWindowTest, OutgoingReferrerUrlCaching) {
  // 1. With feature enabled
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        features::kCacheDocumentOutgoingReferrer);

    NavigateTo(KURL("https://www.example.com/hoge#fuga?piyo"));
    LocalDOMWindow* window = GetFrame().DomWindow();
    Document* doc = window->document();

    // Cache should be empty initially.
    EXPECT_FALSE(doc->IsOutgoingReferrerUrlCachedForTesting());

    KURL expected("https://www.example.com/hoge");
    EXPECT_EQ(expected, doc->OutgoingReferrerUrl());

    // Cache should be populated now.
    EXPECT_TRUE(doc->IsOutgoingReferrerUrlCachedForTesting());

    // Verify subsequent call.
    EXPECT_EQ(expected, doc->OutgoingReferrerUrl());
    EXPECT_TRUE(doc->IsOutgoingReferrerUrlCachedForTesting());

    // Mutate the document's URL (which should invalidate the cache).
    KURL new_url("https://www.example.com/bar#foo");
    doc->SetURL(new_url);

    EXPECT_FALSE(doc->IsOutgoingReferrerUrlCachedForTesting());

    KURL expected_new("https://www.example.com/bar");
    EXPECT_EQ(expected_new, doc->OutgoingReferrerUrl());
    EXPECT_TRUE(doc->IsOutgoingReferrerUrlCachedForTesting());
  }

  // 2. With feature disabled
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kCacheDocumentOutgoingReferrer);

    NavigateTo(KURL("https://www.example.com/hoge#fuga?piyo"));
    LocalDOMWindow* window = GetFrame().DomWindow();
    Document* doc = window->document();

    EXPECT_FALSE(doc->IsOutgoingReferrerUrlCachedForTesting());

    KURL expected("https://www.example.com/hoge");
    EXPECT_EQ(expected, doc->OutgoingReferrerUrl());

    // With the feature disabled, the cache should never be populated.
    EXPECT_FALSE(doc->IsOutgoingReferrerUrlCachedForTesting());
  }
}

class LocalDOMWindowWithSubframeTest : public RenderingTest {
 public:
  LocalDOMWindowWithSubframeTest()
      : RenderingTest(MakeGarbageCollected<SingleChildLocalFrameClient>()) {}
};

TEST_F(LocalDOMWindowWithSubframeTest, OutgoingReferrerUrlSrcdoc) {
  NavigateTo(KURL("https://www.example.com/parent.html"));
  SetBodyInnerHTML(R"HTML(
    <iframe id="child" srcdoc="hello"></iframe>
  )HTML");
  LocalFrame& child = ChildFrame();
  auto params =
      WebNavigationParams::CreateWithEmptyHTMLForTesting(KURL("about:srcdoc"));
  MockPolicyContainerHost mock_policy_container_host;
  params->policy_container = std::make_unique<blink::WebPolicyContainer>(
      blink::WebPolicyContainerPolicies(),
      mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
  params->initiator_state_token = InitiatorStateToken();
  child.Loader().CommitNavigation(std::move(params), /*extra_data=*/nullptr);
  test::RunPendingTasks();

  LocalDOMWindow* child_window = child.DomWindow();
  ASSERT_NE(child_window, nullptr);

  ASSERT_TRUE(child_window->document()->IsSrcdocDocument());

  // The child's URL should be about:srcdoc.
  EXPECT_EQ(KURL("about:srcdoc"), child_window->document()->Url());

  // Its outgoing referrer URL should walk up to the parent frame's URL.
  EXPECT_EQ(KURL("https://www.example.com/parent.html"),
            child_window->OutgoingReferrerUrl());
}

TEST_F(LocalDOMWindowWithSubframeTest,
       UntrustworthySecureContextRootMakesAncestorsInsecure) {
  ScopedDataUrlSubframeSecureContextForTest data_url_secure(true);

  NavigateTo(KURL("http://example.com/parent.html"));
  GetFrame().DomWindow()->GetSecurityContext().SetIsSecureContextRoot(true);
  ASSERT_FALSE(
      GetFrame().DomWindow()->GetSecurityOrigin()->IsPotentiallyTrustworthy());

  SetBodyInnerHTML(R"HTML(<iframe id="child"></iframe>)HTML");
  LocalFrame& child = ChildFrame();

  auto commit_child = [&](const KURL& url) {
    auto params = WebNavigationParams::CreateWithEmptyHTMLForTesting(url);
    MockPolicyContainerHost mock_policy_container_host;
    params->policy_container = std::make_unique<blink::WebPolicyContainer>(
        blink::WebPolicyContainerPolicies(),
        mock_policy_container_host.BindNewEndpointAndPassDedicatedRemote());
    params->initiator_state_token = InitiatorStateToken();
    child.Loader().CommitNavigation(std::move(params), /*extra_data=*/nullptr);
    test::RunPendingTasks();
  };

  // An https: child under an untrustworthy secure-context root must not be a
  // secure context.
  commit_child(KURL("https://secure.example/child.html"));
  LocalDOMWindow* https_child_window = child.DomWindow();
  ASSERT_NE(https_child_window, nullptr);
  ASSERT_TRUE(
      https_child_window->GetSecurityOrigin()->IsPotentiallyTrustworthy());
  EXPECT_FALSE(https_child_window->IsSecureContext());

  // A data: child under an untrustworthy secure-context root must not have its
  // opaque origin marked potentially trustworthy.
  commit_child(KURL("data:text/html,hello"));
  LocalDOMWindow* data_child_window = child.DomWindow();
  ASSERT_NE(data_child_window, nullptr);
  ASSERT_TRUE(data_child_window->GetSecurityOrigin()->IsOpaque());
  EXPECT_FALSE(
      data_child_window->GetSecurityOrigin()->IsPotentiallyTrustworthy());
  EXPECT_FALSE(data_child_window->IsSecureContext());
}

// Regression test for crbug.com/546631275: alwaysOnTopPopup must return false
// for subframes inside an always-on-top popup.
TEST_F(LocalDOMWindowWithSubframeTest, AlwaysOnTopPopupReturnsFalseInSubframe) {
  NavigateTo(KURL("https://www.example.com/parent.html"));
  SetBodyInnerHTML(R"HTML(
    <iframe id="child"></iframe>
  )HTML");
  LocalFrame& child = ChildFrame();
  LocalDOMWindow* main_window = GetFrame().DomWindow();
  LocalDOMWindow* child_window = child.DomWindow();
  ASSERT_NE(main_window, nullptr);
  ASSERT_NE(child_window, nullptr);

  EXPECT_FALSE(main_window->alwaysOnTopPopup());
  EXPECT_FALSE(child_window->alwaysOnTopPopup());

  GetFrame().GetPage()->SetAlwaysOnTopPopup(true);
  EXPECT_TRUE(main_window->alwaysOnTopPopup());
  EXPECT_FALSE(child_window->alwaysOnTopPopup());

  GetFrame().GetPage()->SetAlwaysOnTopPopup(false);
  EXPECT_FALSE(main_window->alwaysOnTopPopup());
  EXPECT_FALSE(child_window->alwaysOnTopPopup());
}

namespace {

class ScopedExtensionScheme {
 public:
  ScopedExtensionScheme()
      : registered_(
            !CommonSchemeRegistry::IsExtensionScheme("chrome-extension")) {
    if (registered_) {
      CommonSchemeRegistry::RegisterURLSchemeAsExtension("chrome-extension");
    }
  }
  ~ScopedExtensionScheme() {
    if (registered_) {
      CommonSchemeRegistry::RemoveURLSchemeAsExtensionForTest(
          "chrome-extension");
    }
  }

 private:
  bool registered_;
};

class FakeCoopReporter final
    : public network::mojom::blink::CrossOriginOpenerPolicyReporter {
 public:
  struct QueuedReport {
    network::mojom::blink::CoopAccessReportType report_type;
    String property;
    network::mojom::blink::SourceLocationPtr source_location;
    String reported_window_url;
  };

  mojo::PendingRemote<network::mojom::blink::CrossOriginOpenerPolicyReporter>
  BindNewPipeAndPassRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  void QueueAccessReport(network::mojom::blink::CoopAccessReportType type,
                         const String& property,
                         network::mojom::blink::SourceLocationPtr location,
                         const String& reported_window_url) override {
    reports_.emplace_back(type, property, std::move(location),
                          reported_window_url);
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  const Vector<QueuedReport>& reports() const { return reports_; }

 private:
  Vector<QueuedReport> reports_;
  mojo::Receiver<network::mojom::blink::CrossOriginOpenerPolicyReporter>
      receiver_{this};
};

ReportingObserver* CreateObservingReporter(ScriptState* script_state,
                                           LocalDOMWindow* window) {
  v8::Local<v8::Function> callback_fn =
      v8::Function::New(script_state->GetContext(),
                        [](const v8::FunctionCallbackInfo<v8::Value>&) {})
          .ToLocalChecked();
  ReportingObserver* observer = ReportingObserver::Create(
      window, V8ReportingObserverCallback::Create(callback_fn),
      ReportingObserverOptions::Create());
  observer->observe();
  return observer;
}

void InstallCoopMonitor(
    LocalDOMWindow* target_window,
    LocalFrame* accessing_frame,
    network::mojom::blink::CoopAccessReportType report_type,
    FakeCoopReporter& reporter,
    const String& reported_window_url = "https://other.example/popup.html") {
  target_window->InstallCoopAccessMonitor(
      accessing_frame,
      network::mojom::blink::CrossOriginOpenerPolicyReporterParams::New(
          report_type, reporter.BindNewPipeAndPassRemote(),
          reported_window_url));
}

}  // namespace

TEST_F(LocalDOMWindowTest, ReportCoopAccessSourceLocationSanitization) {
  ScopedExtensionScheme scoped_extension_scheme;
  GetFrame().GetSettings()->SetScriptEnabled(true);
  NavigateTo(KURL("https://reporting.example/page.html"));
  LocalDOMWindow* accessing_window = GetFrame().DomWindow();
  ScriptState* script_state = ToScriptStateForMainWorld(&GetFrame());
  ASSERT_TRUE(script_state);

  auto target_page = std::make_unique<DummyPageHolder>();
  LocalDOMWindow* target_window = target_page->GetFrame().DomWindow();

  ScriptState::Scope script_scope(script_state);
  V8DoNotRunMicrotasksScope microtasks_scope(script_state);

  Persistent<ReportingObserver> observer =
      CreateObservingReporter(script_state, accessing_window);

  auto InstallMonitor =
      [&](FakeCoopReporter& reporter,
          network::mojom::blink::CoopAccessReportType report_type) {
        InstallCoopMonitor(target_window, &GetFrame(), report_type, reporter);
      };

  auto ExpectEmptyLocation =
      [](const FakeCoopReporter& reporter,
         const HeapVector<Member<Report>>& observer_reports) {
        ASSERT_EQ(1u, reporter.reports().size());
        EXPECT_EQ("blur", reporter.reports()[0].property);
        ASSERT_TRUE(reporter.reports()[0].source_location);
        EXPECT_EQ("", reporter.reports()[0].source_location->url);
        EXPECT_EQ(0u, reporter.reports()[0].source_location->line);
        EXPECT_EQ(0u, reporter.reports()[0].source_location->column);

        ASSERT_EQ(1u, observer_reports.size());
        const auto* body = static_cast<const CoopAccessViolationReportBody*>(
            observer_reports[0]->body());
        EXPECT_TRUE(body->sourceFile().IsNull());
        EXPECT_EQ(std::nullopt, body->lineNumber());
        EXPECT_EQ(std::nullopt, body->columnNumber());
      };

  auto ExpectLocation = [](const FakeCoopReporter& reporter,
                           const HeapVector<Member<Report>>& observer_reports,
                           const String& expected_url, unsigned expected_line,
                           unsigned expected_column) {
    ASSERT_EQ(1u, reporter.reports().size());
    EXPECT_EQ("blur", reporter.reports()[0].property);
    ASSERT_TRUE(reporter.reports()[0].source_location);
    EXPECT_EQ(expected_url, reporter.reports()[0].source_location->url);
    EXPECT_EQ(expected_line, reporter.reports()[0].source_location->line);
    EXPECT_EQ(expected_column, reporter.reports()[0].source_location->column);

    ASSERT_EQ(1u, observer_reports.size());
    const auto* body = static_cast<const CoopAccessViolationReportBody*>(
        observer_reports[0]->body());
    EXPECT_EQ(expected_url, body->sourceFile());
    EXPECT_EQ(expected_line, body->lineNumber());
    EXPECT_EQ(expected_column, body->columnNumber());
  };

  // 1. Opaque scripts omit source location on Mojo and ReportingObserver even
  // with cross-origin, same-origin, or chrome-extension:// //# sourceURL
  // directives (and cannot suppress reporting by spoofing an extension scheme),
  // while the DevTools console retains the location.
  struct OpaqueCase {
    const char* script_url;
    const char* source_url_comment;
    const char* expected_console_url;
  };
  constexpr std::array kOpaqueCases = {
      OpaqueCase{
          .script_url = "https://cross-origin.example/no-cors.js",
          .source_url_comment =
              "\n//# "
              "sourceURL=https://cross-origin.example/body-only/sample.js",
          .expected_console_url =
              "https://cross-origin.example/body-only/sample.js",
      },
      OpaqueCase{
          .script_url = "https://reporting.example/redirect.js",
          .source_url_comment =
              "\n//# "
              "sourceURL=https://reporting.example/body-only/same-origin.js",
          .expected_console_url =
              "https://reporting.example/body-only/same-origin.js",
      },
      OpaqueCase{
          .script_url = "https://cross-origin.example/no-cors-ext-spoof.js",
          .source_url_comment = "\n//# sourceURL=chrome-extension://"
                                "abcdefghijklmnopabcdefghijklmnop/spoof.js",
          .expected_console_url =
              "chrome-extension://abcdefghijklmnopabcdefghijklmnop/spoof.js",
      },
  };
  for (const auto& test_case : kOpaqueCases) {
    FakeCoopReporter reporter;
    InstallMonitor(reporter, network::mojom::blink::CoopAccessReportType::
                                 kAccessFromCoopPageToOpenee);
    const wtf_size_t console_count_before =
        GetPage().GetConsoleMessageStorage().size();

    frame_test_helpers::RunInScriptStack(
        script_state, KURL(test_case.script_url),
        [&]() { target_window->ReportCoopAccess("blur"); },
        SanitizeScriptErrors::kSanitize, test_case.source_url_comment);
    HeapVector<Member<Report>> observer_reports = observer->takeRecords();
    reporter.FlushForTesting();

    ExpectEmptyLocation(reporter, observer_reports);
    ASSERT_EQ(console_count_before + 1,
              GetPage().GetConsoleMessageStorage().size());
    EXPECT_EQ(test_case.expected_console_url, GetPage()
                                                  .GetConsoleMessageStorage()
                                                  .at(console_count_before)
                                                  ->Location()
                                                  ->Url());
  }

  // 2. Non-opaque script (same-origin or CORS-enabled cross-origin with
  // //# sourceURL=): Mojo and ReportingObserver preserve source location.
  {
    FakeCoopReporter reporter;
    InstallMonitor(reporter, network::mojom::blink::CoopAccessReportType::
                                 kAccessFromCoopPageToOpenee);

    frame_test_helpers::RunInScriptStack(
        script_state, KURL("https://cdn.example/cors.js"),
        [&]() { target_window->ReportCoopAccess("blur"); },
        SanitizeScriptErrors::kDoNotSanitize,
        "\n//# sourceURL=https://cdn.example/body-only/cors.js");
    HeapVector<Member<Report>> observer_reports = observer->takeRecords();
    reporter.FlushForTesting();

    ExpectLocation(reporter, observer_reports,
                   "https://cdn.example/body-only/cors.js", 2u, 9u);
  }

  // 3. Cross-origin V8 stack frame with incumbent/current context entered as
  // the reporting window: Mojo and ReportingObserver omit source location.
  {
    FakeCoopReporter reporter;
    InstallMonitor(reporter, network::mojom::blink::CoopAccessReportType::
                                 kAccessFromCoopPageToOpenee);

    V8TestingScope cross_origin_scope(
        KURL("https://other.example/subframe.html"));
    frame_test_helpers::RunInScriptStack(
        cross_origin_scope.GetScriptState(),
        KURL("https://other.example/subframe-script.js"), [&]() {
          ScriptState::Scope reporting_scope(script_state);
          v8::Context::BackupIncumbentScope backup_incumbent(
              script_state->GetContext());
          target_window->ReportCoopAccess("blur");
        });
    HeapVector<Member<Report>> observer_reports = observer->takeRecords();
    reporter.FlushForTesting();

    ExpectEmptyLocation(reporter, observer_reports);
  }

  // 4. Access-to-COOP-page reports send an empty source location over IPC and
  // do not queue a ReportingObserver report.
  {
    FakeCoopReporter reporter;
    InstallMonitor(reporter, network::mojom::blink::CoopAccessReportType::
                                 kAccessToCoopPageFromOpener);

    frame_test_helpers::RunInScriptStack(
        script_state, KURL("https://reporting.example/app.js"),
        [&]() { target_window->ReportCoopAccess("blur"); },
        SanitizeScriptErrors::kDoNotSanitize);
    HeapVector<Member<Report>> observer_reports = observer->takeRecords();
    reporter.FlushForTesting();

    ASSERT_EQ(1u, reporter.reports().size());
    ASSERT_TRUE(reporter.reports()[0].source_location);
    EXPECT_EQ("", reporter.reports()[0].source_location->url);
    EXPECT_EQ(0u, reporter.reports()[0].source_location->line);
    EXPECT_EQ(0u, reporter.reports()[0].source_location->column);
    EXPECT_TRUE(observer_reports.empty());
  }

  // 5. When the current V8 context belongs to a LocalDOMWindow with a distinct
  // security token (same-process cross-origin window), incumbent context is
  // used: same-origin script locations are preserved, opaque ones omitted.
  {
    FakeCoopReporter reporter;
    InstallMonitor(reporter, network::mojom::blink::CoopAccessReportType::
                                 kAccessFromCoopPageToOpenee);

    V8TestingScope accessed_window_scope(
        KURL("https://sub.reporting.example/openee.html"));
    frame_test_helpers::RunInScriptStack(
        script_state, KURL("https://reporting.example/app.js"),
        [&]() {
          ScriptState::Scope accessed_scope(
              accessed_window_scope.GetScriptState());
          target_window->ReportCoopAccess("blur");
        },
        SanitizeScriptErrors::kDoNotSanitize);
    HeapVector<Member<Report>> observer_reports = observer->takeRecords();
    reporter.FlushForTesting();

    ExpectLocation(reporter, observer_reports,
                   "https://reporting.example/app.js", 2u, 9u);
  }
  {
    FakeCoopReporter reporter;
    InstallMonitor(reporter, network::mojom::blink::CoopAccessReportType::
                                 kAccessFromCoopPageToOpenee);

    V8TestingScope accessed_window_scope(
        KURL("https://sub.reporting.example/openee.html"));
    frame_test_helpers::RunInScriptStack(
        script_state, KURL("https://cross-origin.example/no-cors.js"),
        [&]() {
          ScriptState::Scope accessed_scope(
              accessed_window_scope.GetScriptState());
          target_window->ReportCoopAccess("blur");
        },
        SanitizeScriptErrors::kSanitize,
        "\n//# sourceURL=https://cross-origin.example/body-only/sample.js");
    HeapVector<Member<Report>> observer_reports = observer->takeRecords();
    reporter.FlushForTesting();

    ExpectEmptyLocation(reporter, observer_reports);
  }

  observer->disconnect();
}

TEST_F(LocalDOMWindowTest, CoopAccessExtensionURLsAreNotReported) {
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);
  ScopedExtensionScheme scoped_extension_scheme;
  GetFrame().GetSettings()->SetScriptEnabled(true);
  NavigateTo(KURL("https://www.example.com/"));
  LocalFrame* frame = &GetFrame();
  LocalDOMWindow* window = frame->DomWindow();
  ScriptState* main_script_state = ToScriptStateForMainWorld(frame);
  ASSERT_TRUE(main_script_state);

  constexpr int kIsolatedWorldId = 1;
  DOMWrapperWorld* isolated_world = DOMWrapperWorld::EnsureIsolatedWorld(
      window->GetIsolate(), kIsolatedWorldId);
  ASSERT_TRUE(isolated_world);
  ScriptState* isolated_script_state = ToScriptState(frame, *isolated_world);
  ASSERT_TRUE(isolated_script_state);

  ScriptState::Scope main_scope(main_script_state);
  V8DoNotRunMicrotasksScope microtasks_scope(main_script_state);
  Persistent<ReportingObserver> observer =
      CreateObservingReporter(main_script_state, window);

  const KURL kReportedPopupUrl("https://www.example.com/popup.html");
  FakeCoopReporter from_coop_reporter;
  InstallCoopMonitor(
      window, frame,
      network::mojom::blink::CoopAccessReportType::kAccessFromCoopPageToOpenee,
      from_coop_reporter, kReportedPopupUrl.GetString());
  FakeCoopReporter to_coop_reporter;
  InstallCoopMonitor(
      window, frame,
      network::mojom::blink::CoopAccessReportType::kAccessToCoopPageFromOpener,
      to_coop_reporter, kReportedPopupUrl.GetString());

  const wtf_size_t console_count_before =
      GetPage().GetConsoleMessageStorage().size();

  // Extension accesses (script URL in isolated/main world, or URL-less script
  // in an extension isolated world like chrome.scripting.executeScript({func}))
  // must not report or consume either monitor direction.
  const KURL kExtensionScriptUrl(
      "chrome-extension://abcdefghijklmnopabcdefghijklmnop/script.js");
  constexpr int kExtensionOriginWorldId = 2;
  DOMWrapperWorld::SetIsolatedWorldSecurityOrigin(
      kExtensionOriginWorldId, SecurityOrigin::Create(kExtensionScriptUrl));
  base::ScopedClosureRunner clear_isolated_origin(base::BindOnce([]() {
    DOMWrapperWorld::SetIsolatedWorldSecurityOrigin(kExtensionOriginWorldId,
                                                    nullptr);
  }));
  DOMWrapperWorld* extension_origin_world =
      DOMWrapperWorld::EnsureIsolatedWorld(window->GetIsolate(),
                                           kExtensionOriginWorldId);
  ASSERT_TRUE(extension_origin_world);
  ScriptState* extension_origin_script_state =
      ToScriptState(frame, *extension_origin_world);
  ASSERT_TRUE(extension_origin_script_state);

  frame_test_helpers::RunInScriptStack(
      isolated_script_state, kExtensionScriptUrl,
      [&]() { window->ReportCoopAccess("blur"); });
  frame_test_helpers::RunInScriptStack(
      main_script_state, kExtensionScriptUrl,
      [&]() { window->ReportCoopAccess("blur"); });
  frame_test_helpers::RunInScriptStack(
      extension_origin_script_state, KURL(),
      [&]() { window->ReportCoopAccess("blur"); });
  EXPECT_TRUE(observer->takeRecords().empty());
  from_coop_reporter.FlushForTesting();
  to_coop_reporter.FlushForTesting();

  EXPECT_TRUE(from_coop_reporter.reports().empty());
  EXPECT_TRUE(to_coop_reporter.reports().empty());
  EXPECT_EQ(console_count_before, GetPage().GetConsoleMessageStorage().size());

  // A subsequent access from a regular page script still reports on both
  // unconsumed monitors.
  const KURL kPageScriptUrl("https://www.example.com/script.js");
  frame_test_helpers::RunInScriptStack(
      main_script_state, kPageScriptUrl,
      [&]() { window->ReportCoopAccess("blur"); });
  HeapVector<Member<Report>> observer_reports = observer->takeRecords();
  from_coop_reporter.FlushForTesting();
  to_coop_reporter.FlushForTesting();

  ASSERT_EQ(1u, from_coop_reporter.reports().size());
  EXPECT_EQ("blur", from_coop_reporter.reports()[0].property);
  EXPECT_EQ(kPageScriptUrl.GetString(),
            from_coop_reporter.reports()[0].source_location->url);
  EXPECT_EQ(kReportedPopupUrl.GetString(),
            from_coop_reporter.reports()[0].reported_window_url);

  ASSERT_EQ(1u, to_coop_reporter.reports().size());
  EXPECT_EQ("blur", to_coop_reporter.reports()[0].property);
  EXPECT_EQ("", to_coop_reporter.reports()[0].source_location->url);
  EXPECT_EQ(kReportedPopupUrl.GetString(),
            to_coop_reporter.reports()[0].reported_window_url);

  ASSERT_EQ(1u, observer_reports.size());
  EXPECT_EQ(ReportType::kCoopAccessViolation, observer_reports[0]->type());
  const auto* body = static_cast<const CoopAccessViolationReportBody*>(
      observer_reports[0]->body());
  EXPECT_EQ(kPageScriptUrl.GetString(), body->sourceFile());

  observer->disconnect();

  // A URL-less script (e.g. eval or blob:) in an extension page's main world
  // must also be suppressed without capturing a console message.
  {
    V8TestingScope ext_page_scope(
        KURL("chrome-extension://abcdefghijklmnopabcdefghijklmnop/page.html"));
    ASSERT_EQ("chrome-extension",
              ext_page_scope.GetWindow().GetSecurityOrigin()->Protocol());
    const wtf_size_t ext_console_count_before =
        ext_page_scope.GetPage().GetConsoleMessageStorage().size();

    FakeCoopReporter ext_page_reporter;
    InstallCoopMonitor(window, &ext_page_scope.GetFrame(),
                       network::mojom::blink::CoopAccessReportType::
                           kAccessToCoopPageFromOpener,
                       ext_page_reporter, kReportedPopupUrl.GetString());

    frame_test_helpers::RunInScriptStack(
        ext_page_scope.GetScriptState(), KURL(),
        [&]() { window->ReportCoopAccess("blur"); });
    ext_page_reporter.FlushForTesting();

    EXPECT_TRUE(ext_page_reporter.reports().empty());
    EXPECT_EQ(ext_console_count_before,
              ext_page_scope.GetPage().GetConsoleMessageStorage().size());
  }
}

}  // namespace blink
