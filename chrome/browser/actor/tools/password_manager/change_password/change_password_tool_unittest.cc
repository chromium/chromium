// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/password_manager/change_password/change_password_tool.h"

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_surface_impl.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tools/page_target_util.h"
#include "chrome/browser/actor/tools/sensitive_data_taint.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/password_manager/chrome_password_change_service.h"
#include "chrome/browser/password_manager/mock_chrome_password_change_service.h"
#include "chrome/browser/password_manager/password_change_service_factory.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_switches.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/task_id.h"
#include "components/autofill/content/common/mojom/autofill_agent.mojom-test-utils.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/origin_gating/core/client_tool.h"
#include "components/origin_gating/core/origin_gating_checker.h"
#include "components/origin_gating/core/task_policy_config.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "components/password_manager/content/browser/content_password_manager_driver_factory.h"
#include "components/password_manager/core/browser/fake_form_fetcher.h"
#include "components/password_manager/core/browser/mock_password_form_cache.h"
#include "components/password_manager/core/browser/mock_password_manager.h"
#include "components/password_manager/core/browser/password_change/mock_password_change_credentials_provider.h"
#include "components/password_manager/core/browser/password_form_manager.h"
#include "components/password_manager/core/browser/password_save_manager_impl.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/stub_form_saver.h"
#include "components/password_manager/core/browser/stub_password_manager_client.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "net/base/schemeful_site.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "ui/gfx/geometry/point.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {
namespace {

using ::base::test::TestFuture;
using ::optimization_guide::DocumentIdentifierUserData;
using ::optimization_guide::proto::AnnotatedPageContent;
using ::optimization_guide::proto::ContentNode;
using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

ContentNode* AddNodeToSubframeObservation(AnnotatedPageContent& observation,
                                          int node_id) {
  ContentNode* node = observation.mutable_root_node()
                          ->mutable_children_nodes(0)
                          ->mutable_children_nodes(0)
                          ->add_children_nodes();
  node->mutable_content_attributes()->set_common_ancestor_dom_node_id(node_id);
  return node;
}

void SetNodeBoundsAndZOrder(ContentNode* node,
                            int x,
                            int y,
                            int width,
                            int height,
                            int z_order = 1) {
  auto* attrs = node->mutable_content_attributes();
  attrs->mutable_interaction_info()->set_document_scoped_z_order(z_order);
  auto* box = attrs->mutable_geometry()->mutable_visible_bounding_box();
  box->set_x(x);
  box->set_y(y);
  box->set_width(width);
  box->set_height(height);
}

class FakePasswordAutofillAgent
    : public autofill::mojom::PasswordAutofillAgentInterceptorForTesting {
 public:
  void BindPendingReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingAssociatedReceiver<autofill::mojom::PasswordAutofillAgent>(
            std::move(handle)));
  }

  void set_on_fill(base::OnceClosure on_fill) { on_fill_ = std::move(on_fill); }

  void set_after_reply(base::OnceClosure after_reply) {
    after_reply_ = std::move(after_reply);
  }

  // autofill::mojom::PasswordAutofillAgentInterceptorForTesting:
  autofill::mojom::PasswordAutofillAgent* GetForwardingInterface() override {
    NOTREACHED();
  }

  void SetLoggingState(bool active) override {}

  void FillChangePasswordForm(
      autofill::FieldRendererId password_element_id,
      autofill::FieldRendererId new_password_element_id,
      autofill::FieldRendererId confirm_password_element_id,
      const std::u16string& old_password,
      const std::u16string& new_password,
      FillChangePasswordFormCallback callback) override {
    if (on_fill_) {
      std::move(on_fill_).Run();
    }
    autofill::FormData form_data;
    std::vector<autofill::FormFieldData> fields;
    for (autofill::FieldRendererId field_id :
         {password_element_id, new_password_element_id,
          confirm_password_element_id}) {
      if (!field_id) {
        continue;
      }
      autofill::FormFieldData field;
      field.set_renderer_id(field_id);
      field.set_is_autofilled_according_to_renderer(true);
      fields.push_back(std::move(field));
    }
    form_data.set_fields(std::move(fields));
    std::move(callback).Run(std::move(form_data));
    if (after_reply_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, std::move(after_reply_));
    }
  }

 private:
  base::OnceClosure on_fill_;
  base::OnceClosure after_reply_;
  mojo::AssociatedReceiver<autofill::mojom::PasswordAutofillAgent> receiver_{
      this};
};

origin_gating::TaskPolicyConfig MakeTaskPolicyConfig(
    origin_gating::TaskPolicyConfig::Location location,
    absl::flat_hash_set<origin_gating::ClientTool> allowed_tools =
        GetAllActorTools()) {
  origin_gating::TaskPolicyConfig::LocationRules rules;
  rules.emplace(std::move(location),
                origin_gating::TaskPolicyConfig::Rule(
                    /*navigation_sources=*/{},
                    {origin_gating::TaskPolicyConfig::Rule::Resource::kSession},
                    std::move(allowed_tools)));
  return origin_gating::TaskPolicyConfig(
      std::move(rules),
      origin_gating::ClientTool(
          optimization_guide::proto::RuleMetadata::CAPABILITY_NAVIGATE));
}

class MockPasswordManagerClient
    : public password_manager::StubPasswordManagerClient {
 public:
  using password_manager::StubPasswordManagerClient::GetPasswordManager;
  MOCK_METHOD(const password_manager::PasswordManagerInterface*,
              GetPasswordManager,
              (),
              (const, override));
};

class ChangePasswordToolTest : public ChromeRenderViewHostTestHarness {
 public:
  ChangePasswordToolTest() = default;
  ~ChangePasswordToolTest() override = default;

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        PasswordChangeServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext*)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<NiceMock<MockChromePasswordChangeService>>();
        })}};
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://example.com"));

    mock_tab_ = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*mock_tab_, GetContents()).WillByDefault(Return(web_contents()));
    actor_surface_ = std::make_unique<ActorSurfaceImpl>(
        ActorSurfaceHandle::CreateForTesting(), mock_tab_->GetHandle());

    ON_CALL(password_client_, GetPasswordManager())
        .WillByDefault(Return(&password_manager_));
    ON_CALL(password_manager_, GetPasswordFormCache())
        .WillByDefault(Return(&form_cache_));
    ON_CALL(form_cache_, GetFormManagers())
        .WillByDefault([this]() -> base::span<const std::unique_ptr<
                                    password_manager::PasswordFormManager>> {
          return form_managers_;
        });

    ON_CALL(delegate_, GetProfile()).WillByDefault(ReturnRef(*profile()));
    SetTaskPolicyConfig(
        MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
            net::SchemefulSite(GURL("https://example.com")))));

    password_manager::ContentPasswordManagerDriverFactory::CreateForWebContents(
        web_contents(), &password_client_);
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRemoteAssociatedInterfaces()
        ->OverrideBinderForTesting(
            autofill::mojom::PasswordAutofillAgent::Name_,
            base::BindRepeating(&FakePasswordAutofillAgent::BindPendingReceiver,
                                base::Unretained(&fake_password_agent_)));
  }

  void TearDown() override {
    if (task_id_) {
      if (ActorKeyedService* actor_service =
              ActorKeyedService::Get(profile())) {
        actor_service->StopTask(task_id_, ActorTask::StoppedReason::kShutdown);
      }
      task_id_ = TaskId();
    }
    form_managers_.clear();
    form_fetchers_.clear();
    actor_surface_.reset();
    mock_tab_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  password_manager::ContentPasswordManagerDriver* MainFrameDriver() {
    return password_manager::ContentPasswordManagerDriver::
        GetForRenderFrameHost(web_contents()->GetPrimaryMainFrame());
  }

  autofill::FormFieldData MakeFormField(int renderer_id) {
    autofill::FormFieldData field;
    field.set_renderer_id(autofill::FieldRendererId(renderer_id));
    field.set_form_control_type(autofill::FormControlType::kInputPassword);
    return field;
  }

  password_manager::PasswordFormManager* AddFormManager(
      std::vector<autofill::FormFieldData> fields,
      password_manager::ContentPasswordManagerDriver* driver = nullptr) {
    if (!driver) {
      driver = MainFrameDriver();
    }
    autofill::FormData form_data;
    form_data.set_url(GURL("https://example.com"));
    form_data.set_action(GURL("https://example.com/submit"));
    form_data.set_renderer_id(autofill::FormRendererId(1));
    form_data.set_fields(std::move(fields));

    auto fetcher = std::make_unique<password_manager::FakeFormFetcher>();
    auto save_manager =
        std::make_unique<password_manager::PasswordSaveManagerImpl>(
            std::make_unique<password_manager::StubFormSaver>(),
            /*account_form_saver=*/nullptr);
    auto manager = std::make_unique<password_manager::PasswordFormManager>(
        &password_client_, driver->AsWeakPtr(), form_data, fetcher.get(),
        std::move(save_manager), /*metrics_recorder=*/nullptr);
    fetcher->NotifyFetchCompleted();

    password_manager::PasswordFormManager* raw_manager = manager.get();
    form_fetchers_.push_back(std::move(fetcher));
    form_managers_.push_back(std::move(manager));
    return raw_manager;
  }

  std::string GetMainFrameDocToken() {
    return DocumentIdentifierUserData::GetOrCreateForCurrentDocument(
               web_contents()->GetPrimaryMainFrame())
        ->serialized_token();
  }

  AnnotatedPageContent CreateObservationWithFieldIds(
      const std::string& doc_token,
      std::initializer_list<int> node_ids) {
    AnnotatedPageContent observation;
    observation.mutable_main_frame_data()
        ->mutable_document_identifier()
        ->set_serialized_token(doc_token);
    auto* root_node = observation.mutable_root_node();
    for (int node_id : node_ids) {
      root_node->add_children_nodes()
          ->mutable_content_attributes()
          ->set_common_ancestor_dom_node_id(node_id);
    }
    return observation;
  }

  struct SubframeTarget {
    std::string child_doc_token;
    content::GlobalRenderFrameHostId child_rfh_id;
    AnnotatedPageContent observation;
  };

  SubframeTarget AddSubframeAndCreateObservation(const GURL& subframe_url,
                                                 int field_id) {
    content::RenderFrameHost* main_rfh = web_contents()->GetPrimaryMainFrame();
    content::RenderFrameHost* child_rfh =
        content::RenderFrameHostTester::For(main_rfh)->AppendChild("subframe");
    std::unique_ptr<content::NavigationSimulator> nav_simulator =
        content::NavigationSimulator::CreateRendererInitiated(subframe_url,
                                                              child_rfh);
    nav_simulator->Commit();
    child_rfh = nav_simulator->GetFinalRenderFrameHost();
    if (url::Origin::Create(subframe_url).opaque()) {
      EXPECT_TRUE(child_rfh->GetLastCommittedOrigin().opaque());
    } else {
      EXPECT_EQ(child_rfh->GetLastCommittedOrigin(),
                url::Origin::Create(subframe_url));
    }

    password_manager::ContentPasswordManagerDriver* child_driver =
        password_manager::ContentPasswordManagerDriver::GetForRenderFrameHost(
            child_rfh);
    CHECK(child_driver);
    AddFormManager({MakeFormField(field_id)}, child_driver);

    std::string main_doc_token = GetMainFrameDocToken();
    std::string child_doc_token =
        DocumentIdentifierUserData::GetOrCreateForCurrentDocument(child_rfh)
            ->serialized_token();

    AnnotatedPageContent observation =
        CreateObservationWithFieldIds(main_doc_token, {});
    auto* iframe_node = observation.mutable_root_node()->add_children_nodes();
    iframe_node->mutable_content_attributes()
        ->mutable_iframe_data()
        ->mutable_frame_data()
        ->mutable_document_identifier()
        ->set_serialized_token(child_doc_token);
    // An iframe content node in APC has a single root child node containing
    // the iframe's document content.
    auto* iframe_root = iframe_node->add_children_nodes();
    iframe_root->add_children_nodes()
        ->mutable_content_attributes()
        ->set_common_ancestor_dom_node_id(field_id);

    return {.child_doc_token = std::move(child_doc_token),
            .child_rfh_id = child_rfh->GetGlobalId(),
            .observation = std::move(observation)};
  }

  void SetTaskPolicyConfig(
      std::optional<origin_gating::TaskPolicyConfig> config) {
    ActorKeyedService* actor_service = ActorKeyedService::Get(profile());
    CHECK(actor_service);
    if (task_id_) {
      actor_service->StopTask(task_id_, ActorTask::StoppedReason::kShutdown);
    }
    task_id_ = actor_service->CreateTask(TestTaskSourceInfo(),
                                         NoEnterprisePolicyChecker());
    if (config.has_value()) {
      ActorTask* task = actor_service->GetTask(task_id_);
      CHECK(task);
      task->GetExecutionEngine()
          .GetOriginGatingChecker()
          .task_policy_config_slot()
          .Assign(std::move(*config));
    }
  }

  TaskId task_id() const { return task_id_; }
  NiceMock<MockToolDelegate>& delegate() { return delegate_; }
  ActorSurface& actor_surface() { return *actor_surface_; }
  MockChromePasswordChangeService& password_change_service() {
    return *static_cast<MockChromePasswordChangeService*>(
        PasswordChangeServiceFactory::GetForProfile(profile()));
  }
  std::vector<std::unique_ptr<password_manager::PasswordFormManager>>&
  form_managers() {
    return form_managers_;
  }
  std::unique_ptr<tabs::MockTabInterface>& mock_tab() { return mock_tab_; }
  std::unique_ptr<ActorSurfaceImpl>& actor_surface_impl() {
    return actor_surface_;
  }
  FakePasswordAutofillAgent& fake_password_agent() {
    return fake_password_agent_;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{features::kGlicActor};
  NiceMock<MockPasswordManagerClient> password_client_;
  NiceMock<password_manager::MockPasswordManager> password_manager_;
  NiceMock<password_manager::MockPasswordFormCache> form_cache_;
  std::vector<std::unique_ptr<password_manager::FakeFormFetcher>>
      form_fetchers_;
  std::vector<std::unique_ptr<password_manager::PasswordFormManager>>
      form_managers_;
  NiceMock<MockToolDelegate> delegate_;
  TaskId task_id_;
  std::unique_ptr<tabs::MockTabInterface> mock_tab_;
  std::unique_ptr<ActorSurfaceImpl> actor_surface_;
  FakePasswordAutofillAgent fake_password_agent_;
};

TEST_F(ChangePasswordToolTest, Validate_Succeeds) {
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/
      PageTarget(DomNode{.node_id = 10, .document_identifier = "doc_token_1"}),
      /*new_password_field=*/
      PageTarget(DomNode{.node_id = 20, .document_identifier = "doc_token_1"}),
      /*confirm_new_password_field=*/
      PageTarget(DomNode{.node_id = 30, .document_identifier = "doc_token_1"}),
      /*confirm_button=*/PageTarget(gfx::Point(50, 60)));

  TestFuture<mojom::ActionResultPtr> future;
  tool.Validate(future.GetCallback());
  ExpectOkResult(future);
}

TEST_F(ChangePasswordToolTest, Validate_CoordinatePasswordField_Fails) {
  ChangePasswordTool tool(task_id(), delegate(), actor_surface(),
                          /*current_password_field=*/std::nullopt,
                          /*new_password_field=*/PageTarget(gfx::Point(10, 20)),
                          /*confirm_new_password_field=*/std::nullopt,
                          /*confirm_button=*/std::nullopt);

  TestFuture<mojom::ActionResultPtr> future;
  tool.Validate(future.GetCallback());
  EXPECT_EQ(future.Get()->code, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(future.Get()->message, "Password field targets must be DOM nodes.");
}

TEST_F(ChangePasswordToolTest, Validate_NoPasswordFieldsProvided_Fails) {
  ChangePasswordTool tool(task_id(), delegate(), actor_surface(),
                          /*current_password_field=*/std::nullopt,
                          /*new_password_field=*/std::nullopt,
                          /*confirm_new_password_field=*/std::nullopt,
                          /*confirm_button=*/std::nullopt);

  TestFuture<mojom::ActionResultPtr> future;
  tool.Validate(future.GetCallback());
  EXPECT_EQ(future.Get()->code, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(future.Get()->message,
            "At least one password field must be provided.");
}

TEST_F(ChangePasswordToolTest, Properties) {
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/
      PageTarget(DomNode{.node_id = 10, .document_identifier = "doc_token_1"}),
      /*new_password_field=*/
      PageTarget(DomNode{.node_id = 20, .document_identifier = "doc_token_1"}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/PageTarget(gfx::Point(50, 60)));

  EXPECT_EQ(tool.DebugString(),
            "ChangePasswordTool[current_password_field=DomNode[id=10 "
            "doc_id=doc_token_1], new_password_field=DomNode[id=20 "
            "doc_id=doc_token_1], confirm_new_password_field=null, "
            "confirm_button=50,60]");
  EXPECT_EQ(tool.JournalEvent(), "ChangePassword");
  EXPECT_EQ(tool.GetTargetActorSurface(), actor_surface().GetHandle());
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_Succeeds) {
  AddFormManager({MakeFormField(10), MakeFormField(20), MakeFormField(30)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 30, .document_identifier = doc_token}),
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {10, 20, 30});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  ExpectOkResult(*result);
}

// `Invoke()` taints the target document before sending the passwords to it.
TEST_F(ChangePasswordToolTest, Invoke_TaintsTargetDocument) {
  AddFormManager({MakeFormField(10), MakeFormField(20), MakeFormField(30)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 30, .document_identifier = doc_token}),
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {10, 20, 30});
  ExpectOkResult(*tool.TimeOfUseValidation(&observation));
  EXPECT_FALSE(IsDocumentTainted(*web_contents()->GetPrimaryMainFrame()));

  tool.Invoke(base::DoNothing());

  EXPECT_TRUE(IsDocumentTainted(*web_contents()->GetPrimaryMainFrame()));
}

TEST_F(ChangePasswordToolTest, Invoke_NavigatedAfterValidation_FrameWentAway) {
  AddFormManager({MakeFormField(10), MakeFormField(20), MakeFormField(30)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 30, .document_identifier = doc_token}),
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {10, 20, 30});
  ExpectOkResult(*tool.TimeOfUseValidation(&observation));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/other"));

  TestFuture<mojom::ActionResultPtr> future;
  tool.Invoke(future.GetCallback());
  EXPECT_EQ(future.Get()->code, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_FALSE(IsDocumentTainted(*web_contents()->GetPrimaryMainFrame()));
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_TabWentAway) {
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  actor_surface_impl().reset();
  mock_tab().reset();
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kTabWentAway);
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_NoLastObservation) {
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(nullptr);
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kFormFillingNoLastTabObservation);
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_FieldNotFound) {
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 999, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {10, 20, 30});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kFormFillingFieldNotFound);
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_FieldsInDifferentFrames) {
  content::RenderFrameHost* main_rfh = web_contents()->GetPrimaryMainFrame();
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh)->AppendChild("subframe");
  std::unique_ptr<content::NavigationSimulator> nav_simulator =
      content::NavigationSimulator::CreateRendererInitiated(
          GURL("https://example.com/subframe"), child_rfh);
  nav_simulator->Commit();
  child_rfh = nav_simulator->GetFinalRenderFrameHost();

  std::string main_doc_token = GetMainFrameDocToken();
  std::string child_doc_token =
      DocumentIdentifierUserData::GetOrCreateForCurrentDocument(child_rfh)
          ->serialized_token();

  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(main_doc_token, {10});
  auto* iframe_node = observation.mutable_root_node()->add_children_nodes();
  iframe_node->mutable_content_attributes()
      ->mutable_iframe_data()
      ->mutable_frame_data()
      ->mutable_document_identifier()
      ->set_serialized_token(child_doc_token);
  iframe_node->add_children_nodes()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(20);

  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = main_doc_token}),
      PageTarget(
          DomNode{.node_id = 20, .document_identifier = child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(result->message,
            "All password fields must belong to the same frame.");
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_ConfirmButtonInSameFrame) {
  SubframeTarget subframe = AddSubframeAndCreateObservation(
      GURL("https://accounts.example.com/subframe"), 20);
  AddNodeToSubframeObservation(subframe.observation, 30);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20,
                         .document_identifier = subframe.child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/
      PageTarget(DomNode{.node_id = 30,
                         .document_identifier = subframe.child_doc_token}));
  ExpectOkResult(*tool.TimeOfUseValidation(&subframe.observation));
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_ConfirmButtonInDifferentFrame_Fails) {
  AddFormManager({MakeFormField(10)});
  SubframeTarget subframe = AddSubframeAndCreateObservation(
      GURL("https://accounts.example.com/subframe"), 20);
  AddNodeToSubframeObservation(subframe.observation, 30);
  subframe.observation.mutable_root_node()
      ->add_children_nodes()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(10);

  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 10,
                         .document_identifier = GetMainFrameDocToken()}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/
      PageTarget(DomNode{.node_id = 30,
                         .document_identifier = subframe.child_doc_token}));

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(
      result->message,
      "Confirm button must belong to the same frame as the password fields.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_ConfirmButtonMismatchedNodeAndDocument_Fails) {
  AddFormManager({MakeFormField(10)});
  SubframeTarget subframe = AddSubframeAndCreateObservation(
      GURL("https://accounts.example.com/subframe"), 20);
  AddNodeToSubframeObservation(subframe.observation, 30);
  subframe.observation.mutable_root_node()
      ->add_children_nodes()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(10);

  // Node 30 belongs to the subframe, but is paired with the main frame's
  // document identifier.
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 10,
                         .document_identifier = GetMainFrameDocToken()}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/
      PageTarget(DomNode{.node_id = 30,
                         .document_identifier = GetMainFrameDocToken()}));

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(
      result->message,
      "Confirm button must belong to the same frame as the password fields.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_ConfirmButtonCoordinateInSameFrame_Succeeds) {
  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});
  ContentNode* button_node =
      observation.mutable_root_node()->add_children_nodes();
  button_node->mutable_content_attributes()->set_common_ancestor_dom_node_id(
      30);
  SetNodeBoundsAndZOrder(button_node, /*x=*/40, /*y=*/50, /*width=*/100,
                         /*height=*/40);

  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/PageTarget(gfx::Point(50, 60)));

  ExpectOkResult(*tool.TimeOfUseValidation(&observation));
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_ConfirmButtonCoordinateInDifferentFrame_Fails) {
  AddFormManager({MakeFormField(10)});
  // Use a same-origin subframe so it shares the main frame's RenderWidgetHost
  // even under OriginKeyedProcessesByDefault.
  SubframeTarget subframe =
      AddSubframeAndCreateObservation(GURL("https://example.com/subframe"), 20);
  subframe.observation.mutable_root_node()
      ->add_children_nodes()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(10);

  ContentNode* iframe_node =
      subframe.observation.mutable_root_node()->mutable_children_nodes(0);
  SetNodeBoundsAndZOrder(iframe_node, /*x=*/0, /*y=*/0, /*width=*/200,
                         /*height=*/200);
  ContentNode* child_button_node =
      AddNodeToSubframeObservation(subframe.observation, 30);
  SetNodeBoundsAndZOrder(child_button_node, /*x=*/40, /*y=*/50, /*width=*/100,
                         /*height=*/40);

  PageTarget confirm_button(gfx::Point(50, 60));
  std::optional<optimization_guide::TargetNodeInfo> observed_node =
      FindLastObservedNodeForActionTarget(&subframe.observation, confirm_button,
                                          actor_surface().GetHandle());
  ASSERT_TRUE(observed_node.has_value());
  EXPECT_EQ(observed_node->document_identifier.serialized_token(),
            subframe.child_doc_token);
  EXPECT_EQ(
      GetRenderFrameHostFromPageTarget(
          &subframe.observation, actor_surface().GetHandle(), confirm_button),
      content::RenderFrameHost::FromID(subframe.child_rfh_id));

  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 10,
                         .document_identifier = GetMainFrameDocToken()}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/confirm_button);

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(
      result->message,
      "Confirm button must belong to the same frame as the password fields.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_ConfirmButtonCoordinateNotInObservation_Fails) {
  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/PageTarget(gfx::Point(50, 60)));

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(
      result->message,
      "Confirm button must belong to the same frame as the password fields.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_ConfirmButtonTargetingIframeNode_Fails) {
  AddFormManager({MakeFormField(10)});
  std::string main_doc_token = GetMainFrameDocToken();
  SubframeTarget subframe =
      AddSubframeAndCreateObservation(GURL("https://example.com/subframe"), 20);
  subframe.observation.mutable_root_node()
      ->add_children_nodes()
      ->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(10);

  // Give the iframe element in the main frame both a DOM node ID and bounds,
  // with no child nodes inside the iframe covering (50, 60) so coordinate hit
  // testing falls back to the iframe node in the main frame.
  ContentNode* iframe_node =
      subframe.observation.mutable_root_node()->mutable_children_nodes(0);
  iframe_node->mutable_content_attributes()->set_common_ancestor_dom_node_id(
      30);
  SetNodeBoundsAndZOrder(iframe_node, /*x=*/0, /*y=*/0, /*width=*/200,
                         /*height=*/200);

  // Also add an iframe node identified only by CONTENT_ATTRIBUTE_IFRAME.
  ContentNode* bare_iframe_node =
      subframe.observation.mutable_root_node()->add_children_nodes();
  bare_iframe_node->mutable_content_attributes()
      ->set_common_ancestor_dom_node_id(31);
  bare_iframe_node->mutable_content_attributes()->set_attribute_type(
      optimization_guide::proto::CONTENT_ATTRIBUTE_IFRAME);

  for (const PageTarget& target : {
           PageTarget(
               DomNode{.node_id = 30, .document_identifier = main_doc_token}),
           PageTarget(
               DomNode{.node_id = 31, .document_identifier = main_doc_token}),
           PageTarget(gfx::Point(50, 60)),
       }) {
    std::optional<optimization_guide::TargetNodeInfo> observed_node =
        FindLastObservedNodeForActionTarget(&subframe.observation, target,
                                            actor_surface().GetHandle());
    ASSERT_TRUE(observed_node.has_value());
    EXPECT_EQ(observed_node->document_identifier.serialized_token(),
              main_doc_token);

    ChangePasswordTool tool(
        task_id(), delegate(), actor_surface(),
        /*current_password_field=*/std::nullopt,
        PageTarget(
            DomNode{.node_id = 10, .document_identifier = main_doc_token}),
        /*confirm_new_password_field=*/std::nullopt,
        /*confirm_button=*/target);

    mojom::ActionResultPtr result =
        tool.TimeOfUseValidation(&subframe.observation);
    EXPECT_EQ(result->code, mojom::ActionResultCode::kArgumentsInvalid);
    EXPECT_EQ(
        result->message,
        "Confirm button must belong to the same frame as the password fields.");
  }
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_CrossOriginSubframe_Fails) {
  // Use a wildcard container so container gating passes and this test exercises
  // `IsValidFrameAndOriginToFill()` for cross-origin subframes.
  SetTaskPolicyConfig(
      MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
          origin_gating::TaskPolicyConfig::Wildcard())));
  SubframeTarget subframe =
      AddSubframeAndCreateObservation(GURL("https://evil.com/subframe"), 20);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20,
                         .document_identifier = subframe.child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not eligible for password filling.");
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_SameSiteSubframe_Succeeds) {
  SubframeTarget subframe = AddSubframeAndCreateObservation(
      GURL("https://accounts.example.com/subframe"), 20);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20,
                         .document_identifier = subframe.child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  ExpectOkResult(*tool.TimeOfUseValidation(&subframe.observation));
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_UnknownTask_Fails) {
  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      TaskId(9999), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_NoTaskPolicyConfig_Fails) {
  SetTaskPolicyConfig(std::nullopt);
  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_OriginNotCoveredByContainer_Fails) {
  SetTaskPolicyConfig(
      MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
          net::SchemefulSite(GURL("https://other.com")))));
  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_ContainerMissingChangePasswordCapability_Fails) {
  SetTaskPolicyConfig(MakeTaskPolicyConfig(
      origin_gating::TaskPolicyConfig::Location(
          net::SchemefulSite(GURL("https://example.com"))),
      {origin_gating::ClientTool(
           optimization_guide::proto::RuleMetadata::CAPABILITY_CLICK),
       origin_gating::ClientTool(
           optimization_guide::proto::RuleMetadata::CAPABILITY_NAVIGATE)}));
  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_MainFrameHttpDowngradeNotCoveredByContainer_Fails) {
  NavigateAndCommit(GURL("http://example.com"));
  ASSERT_EQ(web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
            url::Origin::Create(GURL("http://example.com")));
  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_SubframeSchemeMismatchNotCoveredByContainer_Fails) {
  SetTaskPolicyConfig(
      MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
          net::SchemefulSite(GURL("http://example.com")))));
  NavigateAndCommit(GURL("http://example.com"));
  ASSERT_EQ(web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
            url::Origin::Create(GURL("http://example.com")));

  SubframeTarget subframe = AddSubframeAndCreateObservation(
      GURL("https://sub.example.com/subframe"), 20);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20,
                         .document_identifier = subframe.child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(
    ChangePasswordToolTest,
    TimeOfUseValidation_SubframeOriginNotCoveredByExactOriginContainer_Fails) {
  SetTaskPolicyConfig(
      MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
          url::Origin::Create(GURL("https://example.com")))));

  SubframeTarget subframe = AddSubframeAndCreateObservation(
      GURL("https://accounts.example.com/subframe"), 20);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20,
                         .document_identifier = subframe.child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_MainFrameNotCoveredForAllowedSubframe_Fails) {
  SetTaskPolicyConfig(
      MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
          url::Origin::Create(GURL("https://accounts.example.com")))));

  SubframeTarget subframe = AddSubframeAndCreateObservation(
      GURL("https://accounts.example.com/subframe"), 20);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20,
                         .document_identifier = subframe.child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_OpaqueTargetOrigin_Fails) {
  // Use a wildcard container so `TaskPolicyConfig::IsActuationAllowed()` would
  // allow the frame and only the explicit opaque-origin guard rejects it.
  SetTaskPolicyConfig(
      MakeTaskPolicyConfig(origin_gating::TaskPolicyConfig::Location(
          origin_gating::TaskPolicyConfig::Wildcard())));
  SubframeTarget subframe =
      AddSubframeAndCreateObservation(GURL("data:text/html,"), 20);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20,
                         .document_identifier = subframe.child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_OpaqueTargetOrigin_BlockedWithSafetyChecksDisabled) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableActorSafetyChecks);
  SetTaskPolicyConfig(std::nullopt);

  SubframeTarget subframe =
      AddSubframeAndCreateObservation(GURL("data:text/html,"), 20);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20,
                         .document_identifier = subframe.child_doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);

  mojom::ActionResultPtr result =
      tool.TimeOfUseValidation(&subframe.observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kUrlBlocked);
  EXPECT_EQ(result->message,
            "Target frame or origin is not covered by the task policy.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_SafetyChecksDisabled_AllowsWithoutContainer) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kDisableActorSafetyChecks);
  SetTaskPolicyConfig(std::nullopt);

  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  ExpectOkResult(*tool.TimeOfUseValidation(&observation));
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_DuplicateFieldIds) {
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kArgumentsInvalid);
  EXPECT_EQ(result->message, "Password field targets must be distinct.");
}

TEST_F(ChangePasswordToolTest, TimeOfUseValidation_FrameWentAway) {
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20});

  web_contents()->RemoveUserData(
      password_manager::ContentPasswordManagerDriverFactory::UserDataKey());

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(result->message,
            "Target frame or password manager driver is unavailable.");
}

TEST_F(ChangePasswordToolTest,
       TimeOfUseValidation_PartiallyUnmanagedFields_Fails) {
  AddFormManager({MakeFormField(10)});

  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {10, 20});

  mojom::ActionResultPtr result = tool.TimeOfUseValidation(&observation);
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  EXPECT_EQ(result->message,
            "Target field is not a valid password field: "
            "new_password_field (id 20).");
}

TEST_F(ChangePasswordToolTest, Invoke_DriverInvalidated_Fails) {
  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();

  EXPECT_CALL(delegate(), EnqueueFollowupAction).Times(0);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/
      PageTarget(DomNode{.node_id = 30, .document_identifier = doc_token}));
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20, 30});

  ExpectOkResult(*tool.TimeOfUseValidation(&observation));

  form_managers().clear();
  web_contents()->RemoveUserData(
      password_manager::ContentPasswordManagerDriverFactory::UserDataKey());

  TestFuture<mojom::ActionResultPtr> future;
  tool.Invoke(future.GetCallback());
  EXPECT_EQ(future.Get()->code, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_FALSE(future.Get()->requires_page_stabilization);
  EXPECT_EQ(future.Get()->message,
            "Target frame or password manager driver is unavailable.");
}

TEST_F(ChangePasswordToolTest, Invoke_NullPasswordChangeService_Fails) {
  PasswordChangeServiceFactory::GetInstance()->SetTestingFactory(
      profile(), BrowserContextKeyedServiceFactory::TestingFactory());
  ASSERT_EQ(PasswordChangeServiceFactory::GetForProfile(profile()), nullptr);

  AddFormManager({MakeFormField(10), MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {10, 20});

  ASSERT_EQ(tool.TimeOfUseValidation(&observation)->code,
            mojom::ActionResultCode::kOk);

  TestFuture<mojom::ActionResultPtr> future;
  tool.Invoke(future.GetCallback());
  mojom::ActionResultPtr result = future.Take();
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  EXPECT_EQ(result->message,
            "No active password change flow to provide credentials.");
}

TEST_F(ChangePasswordToolTest, Invoke_NoPasswordChangeFlow_Fails) {
  EXPECT_CALL(password_change_service(),
              GetCredentialsProviderForActorSurface(
                  actor_surface().GetHandle().raw_value()))
      .WillOnce(Return(nullptr));

  AddFormManager({MakeFormField(10), MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {10, 20});

  ExpectOkResult(*tool.TimeOfUseValidation(&observation));

  TestFuture<mojom::ActionResultPtr> future;
  tool.Invoke(future.GetCallback());
  mojom::ActionResultPtr result = future.Take();
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  EXPECT_EQ(result->message,
            "No active password change flow to provide credentials.");
}

TEST_F(ChangePasswordToolTest, Invoke_CredentialsProviderFails_ReturnsError) {
  NiceMock<password_manager::MockPasswordChangeCredentialsProvider> provider;
  EXPECT_CALL(password_change_service(),
              GetCredentialsProviderForActorSurface(
                  actor_surface().GetHandle().raw_value()))
      .WillOnce(Return(&provider));
  EXPECT_CALL(provider, GetOldPassword())
      .WillOnce(Return(
          base::unexpected(password_manager::PasswordChangeCredentialsProvider::
                               Error::kNoPasswordChangeFlow)));

  AddFormManager({MakeFormField(10), MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      PageTarget(DomNode{.node_id = 10, .document_identifier = doc_token}),
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/std::nullopt);
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {10, 20});

  ExpectOkResult(*tool.TimeOfUseValidation(&observation));

  TestFuture<mojom::ActionResultPtr> future;
  tool.Invoke(future.GetCallback());
  mojom::ActionResultPtr result = future.Take();
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kFormFillingUnknownAutofillError);
  EXPECT_EQ(result->message,
            "No active password change flow to provide credentials.");
}

TEST_F(ChangePasswordToolTest,
       Invoke_ConfirmButtonFrameChangedDuringFill_FailsWithoutClicking) {
  NiceMock<password_manager::MockPasswordChangeCredentialsProvider> provider;
  EXPECT_CALL(password_change_service(),
              GetCredentialsProviderForActorSurface(
                  actor_surface().GetHandle().raw_value()))
      .WillOnce(Return(&provider));
  EXPECT_CALL(provider, GetNewPassword(_))
      .WillOnce(Return(password_manager::PasswordString(u"new_password")));

  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  AnnotatedPageContent initial_observation =
      CreateObservationWithFieldIds(doc_token, {20, 30});
  actor_surface().GetActorTabData()->DidObserveContent(initial_observation,
                                                       ApcSource::kActor);

  EXPECT_CALL(delegate(), EnqueueFollowupAction).Times(0);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/
      PageTarget(DomNode{.node_id = 30, .document_identifier = doc_token}));
  ExpectOkResult(*tool.TimeOfUseValidation(&initial_observation));

  // Update ActorTabData while filling is in flight so node 30 is no longer in
  // the validated frame's observation.
  AnnotatedPageContent updated_observation =
      CreateObservationWithFieldIds(doc_token, {20});
  fake_password_agent().set_on_fill(base::BindOnce(
      [](ActorSurface* surface, AnnotatedPageContent updated) {
        surface->GetActorTabData()->DidObserveContent(updated,
                                                      ApcSource::kActor);
      },
      &actor_surface(), std::move(updated_observation)));

  TestFuture<mojom::ActionResultPtr> future;
  tool.Invoke(future.GetCallback());
  mojom::ActionResultPtr result = future.Take();
  EXPECT_EQ(result->code,
            mojom::ActionResultCode::kFrameLocationChangedSinceObservation);
  EXPECT_TRUE(result->requires_page_stabilization);
  EXPECT_EQ(result->message,
            "Filled new generated password into field with id 20. Confirm "
            "button must belong to the same frame as the password fields.");
}

TEST_F(ChangePasswordToolTest,
       Invoke_TargetFrameNavigatedDuringFill_FailsWithoutClicking) {
  NiceMock<password_manager::MockPasswordChangeCredentialsProvider> provider;
  EXPECT_CALL(password_change_service(),
              GetCredentialsProviderForActorSurface(
                  actor_surface().GetHandle().raw_value()))
      .WillOnce(Return(&provider));
  EXPECT_CALL(provider, GetNewPassword(_))
      .WillOnce(Return(password_manager::PasswordString(u"new_password")));

  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20, 30});
  actor_surface().GetActorTabData()->DidObserveContent(observation,
                                                       ApcSource::kActor);

  EXPECT_CALL(delegate(), EnqueueFollowupAction).Times(0);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/
      PageTarget(DomNode{.node_id = 30, .document_identifier = doc_token}));
  ExpectOkResult(*tool.TimeOfUseValidation(&observation));

  // Navigate the target frame after the fill reply arrives and before
  // OnChangePasswordFormFilled() runs.
  fake_password_agent().set_after_reply(base::BindOnce(
      [](content::WebContents* contents) {
        content::NavigationSimulator::NavigateAndCommitFromBrowser(
            contents, GURL("https://example.com/other"));
      },
      web_contents()));

  TestFuture<mojom::ActionResultPtr> future;
  tool.Invoke(future.GetCallback());
  mojom::ActionResultPtr result = future.Take();
  EXPECT_EQ(result->code, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_TRUE(result->requires_page_stabilization);
  EXPECT_EQ(result->message,
            "Filled new generated password into field with id 20. Target frame "
            "or password manager driver is unavailable.");
}

TEST_F(ChangePasswordToolTest,
       Invoke_TabDestroyedDuringFill_FailsWithoutClicking) {
  NiceMock<password_manager::MockPasswordChangeCredentialsProvider> provider;
  EXPECT_CALL(password_change_service(),
              GetCredentialsProviderForActorSurface(
                  actor_surface().GetHandle().raw_value()))
      .WillOnce(Return(&provider));
  EXPECT_CALL(provider, GetNewPassword(_))
      .WillOnce(Return(password_manager::PasswordString(u"new_password")));

  AddFormManager({MakeFormField(20)});
  std::string doc_token = GetMainFrameDocToken();
  AnnotatedPageContent observation =
      CreateObservationWithFieldIds(doc_token, {20, 30});
  actor_surface().GetActorTabData()->DidObserveContent(observation,
                                                       ApcSource::kActor);

  EXPECT_CALL(delegate(), EnqueueFollowupAction).Times(0);
  ChangePasswordTool tool(
      task_id(), delegate(), actor_surface(),
      /*current_password_field=*/std::nullopt,
      PageTarget(DomNode{.node_id = 20, .document_identifier = doc_token}),
      /*confirm_new_password_field=*/std::nullopt,
      /*confirm_button=*/
      PageTarget(DomNode{.node_id = 30, .document_identifier = doc_token}));
  ExpectOkResult(*tool.TimeOfUseValidation(&observation));

  fake_password_agent().set_on_fill(base::BindOnce(
      [](ChangePasswordToolTest* test) {
        test->actor_surface_impl().reset();
        test->mock_tab().reset();
      },
      this));

  TestFuture<mojom::ActionResultPtr> future;
  tool.Invoke(future.GetCallback());
  mojom::ActionResultPtr result = future.Take();
  EXPECT_EQ(result->code, mojom::ActionResultCode::kTabWentAway);
  EXPECT_TRUE(result->requires_page_stabilization);
  EXPECT_EQ(result->message,
            "Filled new generated password into field with id 20. Target tab "
            "was destroyed before clicking confirm button.");
}

}  // namespace
}  // namespace actor
