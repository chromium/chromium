// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/password_manager/change_password/change_password_tool.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/execute_js_tool_request.h"
#include "chrome/browser/actor/tools/password_manager/change_password/change_password_tool_request.h"
#include "chrome/browser/actor/tools/sensitive_data_taint.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/password_manager/chrome_password_change_service.h"
#include "chrome/browser/password_manager/mock_chrome_password_change_service.h"
#include "chrome/browser/password_manager/password_change_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/shared_types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/origin_gating/core/client_tool.h"
#include "components/origin_gating/core/origin_gating_checker.h"
#include "components/origin_gating/core/task_policy_config.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "components/password_manager/core/browser/password_change/mock_password_change_credentials_provider.h"
#include "components/password_manager/core/browser/password_manager_switches.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/schemeful_site.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {
namespace {

using ::content::EvalJs;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

constexpr char kDefaultOldPassword[] = "provider_current_password";
constexpr char kDefaultNewPassword[] = "provider_new_password";

origin_gating::TaskPolicyConfig MakeTaskPolicyConfig(
    origin_gating::TaskPolicyConfig::Location location) {
  origin_gating::TaskPolicyConfig::LocationRules rules;
  rules.emplace(std::move(location),
                origin_gating::TaskPolicyConfig::Rule(
                    /*navigation_sources=*/{},
                    {origin_gating::TaskPolicyConfig::Rule::Resource::kSession},
                    GetAllActorTools()));
  return origin_gating::TaskPolicyConfig(
      std::move(rules),
      origin_gating::ClientTool(
          optimization_guide::proto::RuleMetadata::CAPABILITY_NAVIGATE));
}

std::optional<DomNode> GetDomNodeInSubframe(
    content::RenderFrameHost& main_frame,
    content::RenderFrameHost& iframe,
    std::string_view iframe_selector,
    std::string_view selector) {
  if (iframe.IsCrossProcessSubframe()) {
    return GetDomNodeOnPage(iframe, selector);
  }
  std::optional<int> node_id = content::GetDOMNodeIdFromLocalSubframe(
      main_frame, iframe_selector, selector);
  std::optional<std::string> doc_id =
      optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
          iframe.GetGlobalFrameToken());
  if (!node_id || !doc_id) {
    return std::nullopt;
  }
  return DomNode{.node_id = *node_id,
                 .document_identifier = std::move(*doc_id)};
}

class ChangePasswordToolBrowserTest : public ActorToolsTest {
 public:
  ChangePasswordToolBrowserTest() = default;
  ~ChangePasswordToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_https_test_server().Start());
    mock_password_change_service_ =
        static_cast<MockChromePasswordChangeService*>(
            PasswordChangeServiceFactory::GetInstance()
                ->SetTestingFactoryAndUse(
                    GetProfile(),
                    base::BindRepeating([](content::BrowserContext*)
                                            -> std::unique_ptr<KeyedService> {
                      return std::make_unique<
                          NiceMock<MockChromePasswordChangeService>>();
                    })));
    ON_CALL(credentials_provider_, GetOldPassword())
        .WillByDefault(Return(password_manager::PasswordString(
            base::ASCIIToUTF16(std::string_view(kDefaultOldPassword)))));
    ON_CALL(credentials_provider_, GetNewPassword(_))
        .WillByDefault(Return(password_manager::PasswordString(
            base::ASCIIToUTF16(std::string_view(kDefaultNewPassword)))));
    ON_CALL(*mock_password_change_service_,
            GetCredentialsProviderForActorSurface(_))
        .WillByDefault(Return(&credentials_provider_));
    SetUpTaskPolicyConfig();
  }

  virtual void SetUpTaskPolicyConfig() {
    AssignTaskPolicyConfig(
        MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
            net::SchemefulSite(GURL("https://example.com")))));
  }

  void AssignTaskPolicyConfig(origin_gating::TaskPolicyConfig config) {
    origin_gating::TaskPolicyConfigSlot& slot =
        execution_engine().GetOriginGatingChecker().task_policy_config_slot();
    CHECK(!slot.has_value());
    slot.Assign(std::move(config));
  }

  void TearDownOnMainThread() override {
    mock_password_change_service_ = nullptr;
    ActorToolsTest::TearDownOnMainThread();
  }

  [[nodiscard]] bool NavigateAndCaptureApc(
      std::string_view path = "/actor/change_password.html") {
    const GURL url = embedded_https_test_server().GetURL("example.com", path);
    if (!content::NavigateToURL(web_contents(), url)) {
      return false;
    }
    GetPageApc();
    return true;
  }

  // Navigates the main frame to `simple_iframe.html`, appends a `#main_submit`
  // button that sets `window.mainButtonClicked = true` on click, navigates
  // `#iframe` to `accounts.example.com/actor/change_password.html`, captures
  // APC, and returns the subframe `RenderFrameHost` (or `nullptr` on failure).
  [[nodiscard]] content::RenderFrameHost*
  NavigateToSubframeWithMainFrameButton() {
    const GURL main_url = embedded_https_test_server().GetURL(
        "example.com", "/actor/simple_iframe.html");
    if (!content::NavigateToURL(web_contents(), main_url)) {
      return nullptr;
    }
    if (!content::ExecJs(main_frame(), R"(
        window.mainButtonClicked = false;
        const button = document.createElement('button');
        button.id = 'main_submit';
        button.textContent = 'Submit';
        button.addEventListener('click', () => {
          window.mainButtonClicked = true;
        });
        document.body.appendChild(button);
    )")) {
      return nullptr;
    }
    const GURL iframe_url = embedded_https_test_server().GetURL(
        "accounts.example.com", "/actor/change_password.html");
    if (!content::NavigateIframeToURL(web_contents(), "iframe", iframe_url)) {
      return nullptr;
    }
    GetPageApc();
    return content::ChildFrameAt(main_frame(), 0);
  }

  MockChromePasswordChangeService* mock_password_change_service() {
    return mock_password_change_service_;
  }

 private:
  NiceMock<password_manager::MockPasswordChangeCredentialsProvider>
      credentials_provider_;
  raw_ptr<MockChromePasswordChangeService> mock_password_change_service_ =
      nullptr;
};

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_AllFields_Succeeds) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_password_node =
      GetDomNodeOnPage(*main_frame(), "#confirm_password");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_password_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          PageTarget(*confirm_password_node),
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Filled old password into field with id %d and new generated "
          "password into field with id %d and confirmation password into field "
          "with id %d.",
          current_password_node->node_id, new_password_node->node_id,
          confirm_password_node->node_id));

  EXPECT_EQ(kDefaultOldPassword,
            EvalJs(main_frame(),
                   "document.getElementById('current_password').value"));
  EXPECT_EQ(
      kDefaultNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ(kDefaultNewPassword,
            EvalJs(main_frame(),
                   "document.getElementById('confirm_password').value"));
}

// Filling passwords taints the document, so model-provided scripts can't read
// them back.
IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_BlocksScriptsInFilledDocument) {
  ASSERT_TRUE(NavigateAndCaptureApc());
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  ASSERT_TRUE(new_password_node);
  EXPECT_FALSE(IsDocumentTainted(*main_frame()));

  std::unique_ptr<ToolRequest> fill_request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          /*confirm_button=*/std::nullopt);
  ActResultFuture fill_result;
  actor_task().Act(ToRequestList(std::move(fill_request)),
                   fill_result.GetCallback());
  ExpectOkResult(fill_result);
  EXPECT_TRUE(IsDocumentTainted(*main_frame()));

  std::unique_ptr<ToolRequest> script_request =
      std::make_unique<ExecuteJsToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          optimization_guide::DocumentIdentifierUserData::
              GetOrCreateForCurrentDocument(main_frame())
                  ->token(),
          "document.getElementById('new_password').value");
  ActResultFuture script_result;
  actor_task().Act(ToRequestList(std::move(script_request)),
                   script_result.GetCallback());
  ExpectErrorResult(script_result,
                    mojom::ActionResultCode::kExecuteJsDocumentTainted);
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_PartialFields_Succeeds) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  ASSERT_TRUE(new_password_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat("Filled new generated password into field with id %d.",
                      new_password_node->node_id));

  EXPECT_EQ("", EvalJs(main_frame(),
                       "document.getElementById('current_password').value"));
  EXPECT_EQ(
      kDefaultNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ("", EvalJs(main_frame(),
                       "document.getElementById('confirm_password').value"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_FillFails_ReturnsError) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  ASSERT_TRUE(new_password_node);

  ASSERT_TRUE(content::ExecJs(
      main_frame(), "document.getElementById('new_password').remove();"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "Found no eligible form to fill.");
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_SomeFieldsFailToFill_ReturnsError) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_button_node);

  ASSERT_TRUE(content::ExecJs(
      main_frame(), "document.getElementById('new_password').remove();"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            absl::StrFormat("Filled old password into field with id %d. Failed "
                            "to fill new generated password into field with id "
                            "%d.",
                            current_password_node->node_id,
                            new_password_node->node_id));
  EXPECT_THAT(EvalJs(main_frame(), "getStableEventLog()").ExtractString(),
              testing::Not(testing::HasSubstr("click")));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_MultipleFieldsFailToFill_ReturnsError) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> cleared_input_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_password_node =
      GetDomNodeOnPage(*main_frame(), "#confirm_password");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(cleared_input_node);
  ASSERT_TRUE(confirm_password_node);

  ASSERT_TRUE(content::ExecJs(
      main_frame(),
      "document.getElementById('new_password').addEventListener("
      "    'keyup', e => { e.target.value = ''; });"
      "document.getElementById('confirm_password').remove();"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*cleared_input_node),
          PageTarget(*confirm_password_node),
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Filled old password into field with id %d. Failed to fill new "
          "generated password into field with id %d and confirmation password "
          "into field with id %d.",
          current_password_node->node_id, cleared_input_node->node_id,
          confirm_password_node->node_id));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_FieldNotAutofilled_ReturnsError) {
  ASSERT_TRUE(NavigateAndCaptureApc());
  ASSERT_TRUE(content::ExecJs(
      main_frame(),
      "document.getElementById('new_password').addEventListener("
      "    'keyup', e => { e.target.value = ''; });"));

  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  ASSERT_TRUE(new_password_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            absl::StrFormat(
                "Failed to fill new generated password into field with id %d.",
                new_password_node->node_id));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_WithConfirmButton_ClicksButton) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_button_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            absl::StrFormat(
                "Filled new generated password into field with id %d. "
                "Triggered click on confirm button with id %d.",
                new_password_node->node_id, confirm_button_node->node_id));

  EXPECT_EQ(
      kDefaultNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ("click", EvalJs(main_frame(), "getStableEventLog()"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_AllFieldsWithConfirmButton_ClicksButton) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_password_node =
      GetDomNodeOnPage(*main_frame(), "#confirm_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_password_node);
  ASSERT_TRUE(confirm_button_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          PageTarget(*confirm_password_node), PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Filled old password into field with id %d and new generated "
          "password into field with id %d and confirmation password into field "
          "with id %d. Triggered click on confirm button with id %d.",
          current_password_node->node_id, new_password_node->node_id,
          confirm_password_node->node_id, confirm_button_node->node_id));

  EXPECT_EQ(kDefaultOldPassword,
            EvalJs(main_frame(),
                   "document.getElementById('current_password').value"));
  EXPECT_EQ(
      kDefaultNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ(kDefaultNewPassword,
            EvalJs(main_frame(),
                   "document.getElementById('confirm_password').value"));
  EXPECT_THAT(EvalJs(main_frame(), "getStableEventLog()").ExtractString(),
              testing::EndsWith("click"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_WithCoordinateConfirmButton_ClicksButton) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  ASSERT_TRUE(new_password_node);
  gfx::Point confirm_button_point = gfx::ToFlooredPoint(
      content::GetCenterCoordinatesOfElementWithId(web_contents(), "submit"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(confirm_button_point));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            absl::StrFormat(
                "Filled new generated password into field with id %d. "
                "Triggered click on confirm button %s.",
                new_password_node->node_id, confirm_button_point.ToString()));

  EXPECT_EQ(
      kDefaultNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ("click", EvalJs(main_frame(), "getStableEventLog()"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_FillFails_DoesNotClickConfirmButton) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_button_node);

  ASSERT_TRUE(content::ExecJs(
      main_frame(), "document.getElementById('new_password').remove();"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "Found no eligible form to fill.");
  EXPECT_EQ("", EvalJs(main_frame(), "getStableEventLog()"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_WithDisabledConfirmButton_FailsClickAfterFill) {
  ASSERT_TRUE(NavigateAndCaptureApc());
  ASSERT_TRUE(content::ExecJs(
      main_frame(), "document.getElementById('submit').disabled = true;"));

  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_button_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kElementDisabled);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      kDefaultNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ("", EvalJs(main_frame(), "getStableEventLog()"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_PasswordFieldsOutsideForm_Succeeds) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/change_password_without_form.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  GetPageApc();

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_password_node =
      GetDomNodeOnPage(*main_frame(), "#confirm_password");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_password_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          PageTarget(*confirm_password_node),
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(kDefaultOldPassword,
            EvalJs(main_frame(),
                   "document.getElementById('current_password').value"));
  EXPECT_EQ(
      kDefaultNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ(kDefaultNewPassword,
            EvalJs(main_frame(),
                   "document.getElementById('confirm_password').value"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_NoPasswordFormOnPage_ReturnsError) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/select_tool.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  GetPageApc();

  std::optional<DomNode> select_node =
      GetDomNodeOnPage(*main_frame(), "#plainSelect");
  ASSERT_TRUE(select_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt, PageTarget(*select_node),
          /*confirm_new_password_field=*/std::nullopt,
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Target field is not a valid password field: new_password_field "
          "(id %d).",
          select_node->node_id));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_NonPasswordFieldPassedAsTarget_ReturnsError) {
  const GURL url = embedded_https_test_server().GetURL(
      "example.com", "/actor/sign_in_page.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));
  GetPageApc();

  std::optional<DomNode> password_node =
      GetDomNodeOnPage(*main_frame(), "#password");
  std::optional<DomNode> username_node =
      GetDomNodeOnPage(*main_frame(), "#username");
  ASSERT_TRUE(password_node);
  ASSERT_TRUE(username_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*password_node), PageTarget(*username_node),
          /*confirm_new_password_field=*/std::nullopt,
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Target field is not a valid password field: new_password_field "
          "(id %d).",
          username_node->node_id));
  EXPECT_EQ("",
            EvalJs(main_frame(), "document.getElementById('password').value"));
  EXPECT_EQ("",
            EvalJs(main_frame(), "document.getElementById('username').value"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_NoActivePasswordChangeFlow_ReturnsError) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_button_node);

  EXPECT_CALL(
      *mock_password_change_service(),
      GetCredentialsProviderForActorSurface(
          ActorSurfaceHandle::From(active_tab()->GetHandle()).raw_value()))
      .WillOnce(Return(nullptr));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "No active password change flow to provide credentials.");
  EXPECT_EQ("", EvalJs(main_frame(),
                       "document.getElementById('current_password').value"));
  EXPECT_EQ("", EvalJs(main_frame(),
                       "document.getElementById('new_password').value"));
  EXPECT_EQ("", EvalJs(main_frame(), "getStableEventLog()"));
}

constexpr char kCliOldPassword[] = "cli_mock_old_password";
constexpr char kCliNewPassword[] = "cli_mock_new_password";

class ChangePasswordToolBrowserTestWithMockPasswords
    : public ChangePasswordToolBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ChangePasswordToolBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        password_manager::kChangePasswordToolMockOldPassword, kCliOldPassword);
    command_line->AppendSwitchASCII(
        password_manager::kChangePasswordToolMockNewPassword, kCliNewPassword);
  }
};

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTestWithMockPasswords,
                       Invoke_SucceedsWithoutActiveFlow) {
  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_password_node =
      GetDomNodeOnPage(*main_frame(), "#confirm_password");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_password_node);

  EXPECT_CALL(*mock_password_change_service(),
              GetCredentialsProviderForActorSurface(_))
      .Times(0);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          PageTarget(*confirm_password_node),
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Filled old password into field with id %d and new generated "
          "password into field with id %d and confirmation password into field "
          "with id %d.",
          current_password_node->node_id, new_password_node->node_id,
          confirm_password_node->node_id));

  EXPECT_EQ(kCliOldPassword,
            EvalJs(main_frame(),
                   "document.getElementById('current_password').value"));
  EXPECT_EQ(
      kCliNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ(kCliNewPassword,
            EvalJs(main_frame(),
                   "document.getElementById('confirm_password').value"));
}

IN_PROC_BROWSER_TEST_F(
    ChangePasswordToolBrowserTest,
    Invoke_FieldsAcrossMultipleFormsAndUnowned_SucceedsAndClicksConfirm) {
  ASSERT_TRUE(
      NavigateAndCaptureApc("/actor/change_password_multiple_forms.html"));

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_password_node =
      GetDomNodeOnPage(*main_frame(), "#confirm_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_password_node);
  ASSERT_TRUE(confirm_button_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          PageTarget(*confirm_password_node), PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Filled old password into field with id %d and new generated "
          "password into field with id %d and confirmation password into field "
          "with id %d. Triggered click on confirm button with id %d.",
          current_password_node->node_id, new_password_node->node_id,
          confirm_password_node->node_id, confirm_button_node->node_id));

  EXPECT_EQ(kDefaultOldPassword,
            EvalJs(main_frame(),
                   "document.getElementById('current_password').value"));
  EXPECT_EQ(
      kDefaultNewPassword,
      EvalJs(main_frame(), "document.getElementById('new_password').value"));
  EXPECT_EQ(kDefaultNewPassword,
            EvalJs(main_frame(),
                   "document.getElementById('confirm_password').value"));
  EXPECT_EQ("click", EvalJs(main_frame(), "getStableEventLog()"));
}

IN_PROC_BROWSER_TEST_F(
    ChangePasswordToolBrowserTest,
    Invoke_MultipleForms_OneFieldRemoved_FailsAndDoesNotClickConfirm) {
  ASSERT_TRUE(
      NavigateAndCaptureApc("/actor/change_password_multiple_forms.html"));

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_password_node =
      GetDomNodeOnPage(*main_frame(), "#confirm_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_password_node);
  ASSERT_TRUE(confirm_button_node);

  ASSERT_TRUE(content::ExecJs(
      main_frame(), "document.getElementById('new_password').remove();"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          PageTarget(*confirm_password_node), PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result,
                    mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Filled old password into field with id %d and confirmation password "
          "into field with id %d. Failed to fill new generated password into "
          "field with id %d.",
          current_password_node->node_id, confirm_password_node->node_id,
          new_password_node->node_id));

  EXPECT_EQ(kDefaultOldPassword,
            EvalJs(main_frame(),
                   "document.getElementById('current_password').value"));
  EXPECT_EQ(kDefaultNewPassword,
            EvalJs(main_frame(),
                   "document.getElementById('confirm_password').value"));
  EXPECT_EQ("", EvalJs(main_frame(), "getStableEventLog()"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_SameSiteSubframeCoveredByContainer_Succeeds) {
  const GURL main_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/simple_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_url));
  const GURL iframe_url = embedded_https_test_server().GetURL(
      "accounts.example.com", "/actor/change_password.html");
  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents(), "iframe", iframe_url));
  GetPageApc();

  content::RenderFrameHost* iframe = content::ChildFrameAt(main_frame(), 0);
  ASSERT_NE(iframe, nullptr);
  std::optional<DomNode> new_password_node =
      GetDomNodeInSubframe(*main_frame(), *iframe, "#iframe", "#new_password");
  ASSERT_TRUE(new_password_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(kDefaultNewPassword,
            EvalJs(iframe, "document.getElementById('new_password').value"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_ConfirmButtonInSameSubframe_Succeeds) {
  const GURL main_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/simple_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_url));
  const GURL iframe_url = embedded_https_test_server().GetURL(
      "accounts.example.com", "/actor/change_password.html");
  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents(), "iframe", iframe_url));
  GetPageApc();

  content::RenderFrameHost* iframe = content::ChildFrameAt(main_frame(), 0);
  ASSERT_NE(iframe, nullptr);
  std::optional<DomNode> new_password_node =
      GetDomNodeInSubframe(*main_frame(), *iframe, "#iframe", "#new_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeInSubframe(*main_frame(), *iframe, "#iframe", "#submit");
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_button_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      absl::StrFormat(
          "Filled new generated password into field with id %d. Triggered "
          "click on confirm button with id %d.",
          new_password_node->node_id, confirm_button_node->node_id));
  EXPECT_EQ(kDefaultNewPassword,
            EvalJs(iframe, "document.getElementById('new_password').value"));
  EXPECT_EQ("click", EvalJs(iframe, "getStableEventLog()"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_ConfirmButtonInDifferentFrame_Fails) {
  EXPECT_CALL(*mock_password_change_service(),
              GetCredentialsProviderForActorSurface(_))
      .Times(0);

  content::RenderFrameHost* iframe = NavigateToSubframeWithMainFrameButton();
  ASSERT_NE(iframe, nullptr);
  std::optional<DomNode> new_password_node =
      GetDomNodeInSubframe(*main_frame(), *iframe, "#iframe", "#new_password");
  std::optional<DomNode> main_submit_node =
      GetDomNodeOnPage(*main_frame(), "#main_submit");
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(main_submit_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(*main_submit_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      "Confirm button must belong to the same frame as the password fields.");
  EXPECT_EQ("",
            EvalJs(iframe, "document.getElementById('new_password').value"));
  EXPECT_EQ(false, EvalJs(main_frame(), "window.mainButtonClicked"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolBrowserTest,
                       Invoke_ConfirmButtonCoordinateInDifferentFrame_Fails) {
  EXPECT_CALL(*mock_password_change_service(),
              GetCredentialsProviderForActorSurface(_))
      .Times(0);

  content::RenderFrameHost* iframe = NavigateToSubframeWithMainFrameButton();
  ASSERT_NE(iframe, nullptr);
  std::optional<DomNode> new_password_node =
      GetDomNodeInSubframe(*main_frame(), *iframe, "#iframe", "#new_password");
  ASSERT_TRUE(new_password_node);
  gfx::Point main_submit_point =
      gfx::ToFlooredPoint(content::GetCenterCoordinatesOfElementWithId(
          web_contents(), "main_submit"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(main_submit_point));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(
      result.Get()[0].tool_result.deprecated_action_result()->message,
      "Confirm button must belong to the same frame as the password fields.");
  EXPECT_EQ("",
            EvalJs(iframe, "document.getElementById('new_password').value"));
  EXPECT_EQ(false, EvalJs(main_frame(), "window.mainButtonClicked"));
}

class ChangePasswordToolCustomContainerBrowserTest
    : public ChangePasswordToolBrowserTest {
 public:
  void SetUpTaskPolicyConfig() override {}
};

IN_PROC_BROWSER_TEST_F(ChangePasswordToolCustomContainerBrowserTest,
                       Invoke_NoContainer_Blocked) {
  EXPECT_CALL(*mock_password_change_service(),
              GetCredentialsProviderForActorSurface(_))
      .Times(0);

  ASSERT_TRUE(NavigateAndCaptureApc());

  std::optional<DomNode> current_password_node =
      GetDomNodeOnPage(*main_frame(), "#current_password");
  std::optional<DomNode> new_password_node =
      GetDomNodeOnPage(*main_frame(), "#new_password");
  std::optional<DomNode> confirm_button_node =
      GetDomNodeOnPage(*main_frame(), "#submit");
  ASSERT_TRUE(current_password_node);
  ASSERT_TRUE(new_password_node);
  ASSERT_TRUE(confirm_button_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          PageTarget(*current_password_node), PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          PageTarget(*confirm_button_node));

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kUrlBlocked);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "Target frame or origin is not covered by the task policy.");
  EXPECT_EQ("", EvalJs(main_frame(),
                       "document.getElementById('current_password').value"));
  EXPECT_EQ("", EvalJs(main_frame(),
                       "document.getElementById('new_password').value"));
  EXPECT_EQ("", EvalJs(main_frame(), "getStableEventLog()"));
}

IN_PROC_BROWSER_TEST_F(ChangePasswordToolCustomContainerBrowserTest,
                       Invoke_SubframeNotCoveredByContainer_Blocked) {
  EXPECT_CALL(*mock_password_change_service(),
              GetCredentialsProviderForActorSurface(_))
      .Times(0);

  const GURL main_url = embedded_https_test_server().GetURL(
      "example.com", "/actor/simple_iframe.html");
  ASSERT_TRUE(content::NavigateToURL(web_contents(), main_url));
  // Assign a container covering only the exact main-frame origin so main-frame
  // gating passes while the same-site subdomain iframe is outside the
  // container.
  AssignTaskPolicyConfig(
      MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
          main_frame()->GetLastCommittedOrigin())));

  const GURL iframe_url = embedded_https_test_server().GetURL(
      "accounts.example.com", "/actor/change_password.html");
  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents(), "iframe", iframe_url));
  GetPageApc();

  content::RenderFrameHost* iframe = content::ChildFrameAt(main_frame(), 0);
  ASSERT_NE(iframe, nullptr);
  std::optional<DomNode> new_password_node =
      GetDomNodeInSubframe(*main_frame(), *iframe, "#iframe", "#new_password");
  ASSERT_TRUE(new_password_node);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<ChangePasswordToolRequest>(
          ActorSurfaceHandle::From(active_tab()->GetHandle()),
          /*current_password_field=*/std::nullopt,
          PageTarget(*new_password_node),
          /*confirm_new_password_field=*/std::nullopt,
          /*confirm_button=*/std::nullopt);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kUrlBlocked);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "Target frame or origin is not covered by the task policy.");
  EXPECT_EQ("",
            EvalJs(iframe, "document.getElementById('new_password').value"));
}

}  // namespace
}  // namespace actor
