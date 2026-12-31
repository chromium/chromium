// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TOOLS_TEST_UTIL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TOOLS_TEST_UTIL_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/weak_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/optional_ref.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/password_manager/core/browser/actor_login/actor_login_quality_logger_interface.h"
#include "components/password_manager/core/browser/actor_login/actor_login_service.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/webid/identity_credential_source.h"
#include "testing/gmock/include/gmock/gmock.h"

class GURL;
class TabListInterface;

namespace content {
class WebContents;
}

namespace gfx {
class RectF;
}

namespace actor_login {
class ActorLoginDelegateClient;
}

namespace origin_gating {
class TaskPolicyConfig;
}  // namespace origin_gating

namespace actor {

class MockToolDelegate : public ToolDelegate {
 public:
  MockToolDelegate();
  ~MockToolDelegate() override;

  MOCK_METHOD(Profile&, GetProfile, (), (override));
  MOCK_METHOD(AggregatedJournal&, GetJournal, (), (override));
  MOCK_METHOD(actor_login::ActorLoginService&,
              GetActorLoginService,
              (),
              (override));
  MOCK_METHOD(autofill::ActorFormFillingService&,
              GetActorFormFillingService,
              (),
              (override));
  MOCK_METHOD(autofill::ActorOneTimeTokenFillingService&,
              GetActorOneTimeTokenFillingService,
              (),
              (override));
  MOCK_METHOD(favicon::FaviconService*, GetFaviconService, (), (override));
  MOCK_METHOD(const EnterprisePolicyChecker&,
              GetEnterprisePolicyChecker,
              (),
              (const, override));
  MOCK_METHOD(void,
              IsAcceptableNavigationDestination,
              (const GURL&, DecisionCallbackWithReason),
              (override));
  MOCK_METHOD(void,
              PromptToSelectCredential,
              (const std::vector<actor_login::Credential>&,
               (const base::flat_map<std::string, gfx::Image>&),
               CredentialSelectedCallback),
              (override));
  MOCK_METHOD(void,
              SetUserSelectedCredential,
              (const CredentialWithPermission&, base::OnceClosure),
              (override));
  MOCK_METHOD(const std::optional<CredentialWithPermission>,
              GetUserSelectedCredential,
              (const url::Origin&),
              (const, override));
  MOCK_METHOD(void,
              RequestToShowAutofillSuggestions,
              (std::vector<autofill::ActorFormFillingRequest>,
               base::WeakPtr<AutofillSelectionDialogEventHandler>,
               AutofillSuggestionSelectedCallback),
              (override));
  MOCK_METHOD(void,
              RequestToShowGmailOtpOptInDialog,
              (GmailOtpOptInCallback),
              (override));
  MOCK_METHOD(void,
              RequestToShowGmailOtpConfirmationDialog,
              (const std::string&,
               const std::string&,
               GmailOtpConfirmationCallback),
              (override));
  MOCK_METHOD(bool, CanInterruptForFocus, (), (const, override));
  MOCK_METHOD(void, InterruptFromTool, (), (override));
  MOCK_METHOD(void, InterruptFromTool, (bool), (override));
  MOCK_METHOD(void, UninterruptFromTool, (), (override));
  MOCK_METHOD(void,
              EnqueueFollowupAction,
              (std::unique_ptr<ToolRequest>),
              (override));
  MOCK_METHOD(void,
              AddActorSurface,
              (ActorSurfaceHandle,
               bool,
               base::OnceCallback<void(mojom::ActionResultPtr)>),
              (override));
  MOCK_METHOD(bool, HasActorSurface, (ActorSurfaceHandle), (override));
  MOCK_METHOD(void, RemoveActorSurface, (ActorSurfaceHandle), (override));
  MOCK_METHOD(void, FailCurrentTool, (mojom::ActionResultCode), (override));
  MOCK_METHOD(base::WeakPtr<actor_login::ActionSequenceDelegate>,
              GetActionSequenceDelegate,
              (),
              (override));
  MOCK_METHOD(BeginDeferredActionCompletionCallback,
              GetBeginDeferredActionCompletionCallback,
              (),
              (override));
  MOCK_METHOD(void,
              OnActionTargetFrameResolved,
              (content::RenderFrameHost&),
              (override));
  MOCK_METHOD(bool, SupportsOffscreenTabCreation, (), (const, override));
  MOCK_METHOD(base::optional_ref<const origin_gating::TaskPolicyConfig>,
              GetTaskPolicyConfig,
              (),
              (const, override));
};

actor_login::Credential MakeTestCredential(const std::u16string& username,
                                           const GURL& url,
                                           bool immediately_available_to_login);
actor_login::Credential MakeTestCredentialFederated(
    const std::u16string& username,
    const GURL& url);

class MockActorLoginService : public actor_login::ActorLoginService {
 public:
  MockActorLoginService();
  ~MockActorLoginService() override;

  // `actor_login::ActorLoginService`:
  void GetCredentials(
      actor_login::ActorLoginDelegateClient* client,
      bool has_sign_in_with_google_button,
      scoped_refptr<actor_login::ActorLoginQualityLoggerInterface> mqls_logger,
      actor_login::CredentialsOrErrorReply callback) override;
  void AttemptLogin(
      actor_login::ActorLoginDelegateClient* client,
      const actor_login::Credential& credential,
      bool should_store_permission,
      scoped_refptr<actor_login::ActorLoginQualityLoggerInterface> mqls_logger,
      base::TimeTicks attempt_login_tool_start_time,
      actor_login::FrameFillingStartedCallback frame_filling_started_cb,
      actor_login::LoginStatusResultOrErrorReply callback,
      base::WeakPtr<actor_login::ActionSequenceDelegate>
          action_sequence_delegate) override;
  void AuthorizeFilling(
      actor_login::ActorLoginDelegateClient* client,
      const actor_login::Credential& credential,
      base::WeakPtr<password_manager::PasswordManagerDriver> target_frame,
      actor_login::PasswordOrErrorReply callback) override;

  void SetCredentials(const actor_login::CredentialsOrError& credentials);

  void SetCredential(const actor_login::Credential& credential);

  void SetLoginStatus(actor_login::LoginStatusResultOrError login_status);

  // Makes `AttemptLogin()` report `frame_ids` as the frames it fills, before
  // replying. Otherwise, the frame filling started callback is saved for
  // `last_frame_filling_started_cb()`.
  void SetFramesReportedAsFilled(
      std::vector<content::FrameTreeNodeId> frame_ids);

  using FederatedLoginResumeCallback =
      base::OnceCallback<void(content::webid::FederatedLoginResult)>;
  using FederatedLoginDelayCallback =
      base::OnceCallback<void(FederatedLoginResumeCallback)>;
  void SetFederatedLoginDelay(
      FederatedLoginDelayCallback on_federated_login_delay);

  const std::optional<actor_login::Credential>& last_credential_used() const;
  bool last_permission_was_permanent() const;
  bool last_sequence_succeeded() const;
  actor_login::FrameFillingStartedCallback last_frame_filling_started_cb();

 private:
  void OnActionSequenceEnded(bool success);

  static void OnFederatedLoginResume(
      content::WebContents* web_contents,
      content::webid::FederatedLoginResult result);

  actor_login::CredentialsOrError credentials_;
  actor_login::LoginStatusResultOrError login_status_;
  std::optional<std::vector<content::FrameTreeNodeId>>
      frames_reported_as_filled_;

  base::WeakPtr<actor_login::ActionSequenceDelegate> action_sequence_delegate_;
  base::CallbackListSubscription action_sequence_subscription_;
  FederatedLoginDelayCallback on_federated_login_delay_;

  std::optional<actor_login::Credential> last_credential_used_;
  bool last_permission_was_permanent_ = false;
  std::optional<bool> last_sequence_succeeded_;
  actor_login::FrameFillingStartedCallback last_frame_filling_started_cb_;
};

inline constexpr int32_t kNonExistentContentNodeId =
    std::numeric_limits<int32_t>::max();

class ActorToolsTest : public PlatformBrowserTest {
 public:
  ActorToolsTest();
  ActorToolsTest(const ActorToolsTest&) = delete;
  ActorToolsTest& operator=(const ActorToolsTest&) = delete;
  ~ActorToolsTest() override;

  // Skips the test, before the browser is launched, on OS versions where
  // actor isn't supported.
  void SetUp() override;
  void SetUpOnMainThread() override;
  void SetUpCommandLine(base::CommandLine* command_line) override;
  void TearDownOnMainThread() override;

  void GoBack();
  void TinyWait();

  content::WebContents* web_contents();
  tabs::TabInterface* active_tab();
  content::RenderFrameHost* main_frame();

  // The tab list of the window containing `active_tab()`.
  TabListInterface* tab_list();

  // Opens `url` in a new tab in the current window, waits for it to load, and
  // makes it the active tab. Fails the test on error.
  void OpenForegroundTab(const GURL& url);

  ExecutionEngine& execution_engine();
  ActorKeyedService& actor_keyed_service() const;
  ActorTask& actor_task() const;

  void GetPageApc();

 protected:
  TaskId CreateNewTask();

  void SetPageContent(
      base::OnceClosure quit_closure,
      optimization_guide::AIPageContentResultOrError page_content);

  void StubNavigationConfirmationRequest(bool permission_granted);

  TaskId task_id_;
  testing::NiceMock<MockActorTaskDelegate> mock_task_delegate_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::HistogramTester histogram_tester_for_init_;
  base::ScopedTempDir temp_dir_;
  bool previous_suppress_confirm_dialog_ = false;
};

gfx::RectF GetBoundingClientRect(content::RenderFrameHost& rfh,
                                 std::string_view query);

#if BUILDFLAG(IS_ANDROID)
// Simulates Chrome having no visible activities on Android for the lifetime of
// this guard and cleans up provisioned background sessions upon destruction.
class ScopedAndroidBackgroundStateForTesting {
 public:
  ScopedAndroidBackgroundStateForTesting();
  ~ScopedAndroidBackgroundStateForTesting();

  ScopedAndroidBackgroundStateForTesting(
      const ScopedAndroidBackgroundStateForTesting&) = delete;
  ScopedAndroidBackgroundStateForTesting& operator=(
      const ScopedAndroidBackgroundStateForTesting&) = delete;
};

// Returns true if `tab` is non-null and currently attached to Android offscreen
// rendering. Returns false if `tab` is nullptr. Does not retain `tab`.
bool IsAndroidOffscreenTab(const tabs::TabInterface* tab);
#endif

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TOOLS_TEST_UTIL_H_
