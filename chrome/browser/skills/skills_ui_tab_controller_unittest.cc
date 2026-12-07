// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/skills/skills_ui_tab_controller.h"

#include <memory>
#include <string>
#include <variant>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/skills/features.h"
#include "components/skills/public/skill.h"
#include "components/skills/public/skill.mojom.h"
#include "components/skills/public/skills_metrics.h"
#include "components/skills/public/skills_prefs.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;

namespace skills {
namespace {

constexpr char kTestSkillId[] = "test_skill_id";

class TestSkillsUiTabController : public SkillsUiTabController {
 public:
  TestSkillsUiTabController(tabs::TabInterface& tab, Profile* profile)
      : SkillsUiTabController(tab), profile_(profile) {}

  raw_ptr<Profile> profile_;
  Skill test_skill_;

  glic::GlicKeyedService* GetGlicService() override {
    return mock_glic_keyed_service_.get();
  }

  Profile* GetProfile() override { return profile_; }

  void SetMockGlicKeyedService(
      std::unique_ptr<glic::MockGlicKeyedService> mock) {
    mock_glic_keyed_service_ = std::move(mock);
  }

  std::unique_ptr<glic::MockGlicKeyedService> mock_glic_keyed_service_;

  const Skill* GetSkill(std::string_view skill_id) override {
    if (skill_id == kTestSkillId) {
      return &test_skill_;
    }
    return nullptr;
  }
};
}  // namespace

class SkillsUiTabControllerTest : public ChromeViewsTestBase {
 public:
  explicit SkillsUiTabControllerTest(
      const std::vector<base::test::FeatureRef>& enabled_features =
          {features::kSkillsEnabled},
      const std::vector<base::test::FeatureRef>& disabled_features = {
          features::kSkillsWebViewV2Enabled}) {
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUp() override {
    ChromeViewsTestBase::SetUp();

    TestingProfileManager* profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);

    EXPECT_CALL(mock_tab_, GetUnownedUserDataHost())
        .WillRepeatedly(ReturnRef(user_data_host_));
    EXPECT_CALL(mock_tab_, GetBrowserWindowInterface())
        .WillRepeatedly(Return(&mock_browser_window_interface_));
    ON_CALL(mock_tab_, GetURL())
        .WillByDefault(Return(GURL("https://example.com")));

    TestingProfile* profile =
        profile_manager->CreateTestingProfile("test_profile");
    glic_test_env_.SetupProfile(profile);

    controller_ =
        std::make_unique<TestSkillsUiTabController>(mock_tab_, profile);
    auto mock_service =
        std::make_unique<testing::NiceMock<glic::MockGlicKeyedService>>(
            profile, identity_test_env_.identity_manager(),
            profile_manager->profile_manager(), &glic_profile_manager_, nullptr,
            nullptr);
    controller_->SetMockGlicKeyedService(std::move(mock_service));
  }

  void TearDown() override {
    controller_.reset();
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
    testing::Mock::VerifyAndClear(&mock_browser_window_interface_);
    testing::Mock::VerifyAndClear(&mock_tab_);

    ChromeViewsTestBase::TearDown();
  }

 protected:
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting
      scoped_glic_bypass_;
  base::HistogramTester histogram_tester_;
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  glic::GlicProfileManager glic_profile_manager_;
  glic::GlicUnitTestEnvironment glic_test_env_;
  base::test::ScopedFeatureList feature_list_;

  ::ui::UnownedUserDataHost user_data_host_;
  tabs::MockTabInterface mock_tab_;
  NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  signin::IdentityTestEnvironment identity_test_env_;

  std::unique_ptr<TestSkillsUiTabController> controller_;
};

TEST_F(SkillsUiTabControllerTest,
       InvokeSkill_CallsInvokeWithAutoSubmit_WhenAutoSubmitTrue) {
  controller_->test_skill_.id = kTestSkillId;
  controller_->test_skill_.prompt = "Test Prompt";

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service, Invoke(testing::_)).Times(0);
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .WillOnce([](glic::InvokeWithAutoSubmitPasskey,
                   const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_EQ(options.skill_id, kTestSkillId);
        EXPECT_EQ(options.prompts.size(), 1u);
        EXPECT_EQ(options.prompts[0], "Test Prompt");
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/true);
}

TEST_F(SkillsUiTabControllerTest, InvokeSkill_CallsInvoke_WhenAutoSubmitFalse) {
  controller_->test_skill_.id = kTestSkillId;
  controller_->test_skill_.prompt = "Test Prompt";

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*mock_glic_keyed_service, Invoke(testing::_))
      .WillOnce([](const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_EQ(options.skill_id, kTestSkillId);
        EXPECT_EQ(options.prompts.size(), 1u);
        EXPECT_EQ(options.prompts[0], "Test Prompt");
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/false);
}

TEST_F(SkillsUiTabControllerTest, InvokeSkill_NoOpWhenDisabled) {
  controller_->profile_->GetPrefs()->SetBoolean(
      skills::prefs::kChromeSkillsEnabled, false);
  controller_->test_skill_.id = kTestSkillId;
  controller_->test_skill_.prompt = "Test Prompt";

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*mock_glic_keyed_service, Invoke(testing::_)).Times(0);

  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/true);
  EXPECT_TRUE(controller_->GetLastInvokedSkillIdForTesting().empty());
}

TEST_F(SkillsUiTabControllerTest, InvokeSkill_LogsUserCreatedInvokeMetrics) {
  controller_->test_skill_.id = kTestSkillId;
  controller_->test_skill_.source =
      sync_pb::SkillSource::SKILL_SOURCE_USER_CREATED;
  controller_->test_skill_.prompt = "Test Prompt";

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(1);

  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/true);

  histogram_tester_.ExpectBucketCount("Skills.Invoke.Action",
                                      SkillsInvokeAction::kUserCreated, 1);
  histogram_tester_.ExpectUniqueSample("Skills.Invoke.Result",
                                       SkillsInvokeResult::kSuccess, 1);
}

TEST_F(SkillsUiTabControllerTest, InvokeSkill_LogsFirstPartyInvokeMetrics) {
  controller_->test_skill_.id = kTestSkillId;
  controller_->test_skill_.source =
      sync_pb::SkillSource::SKILL_SOURCE_FIRST_PARTY;
  controller_->test_skill_.prompt = "Test Prompt";

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(1);

  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/true);

  histogram_tester_.ExpectBucketCount("Skills.Invoke.Action",
                                      SkillsInvokeAction::kFirstParty, 1);
  histogram_tester_.ExpectBucketCount("Skills.Invoke.Action",
                                      SkillsInvokeAction::kUserCreated, 0);
  histogram_tester_.ExpectUniqueSample("Skills.Invoke.Result",
                                       SkillsInvokeResult::kSuccess, 1);
}

// Verifies that invoking an enterprise or enterprise-derived skill logs
// explicit enterprise invoke metrics (kEnterprise and kDerivedFromEnterprise).
TEST_F(SkillsUiTabControllerTest, InvokeSkill_LogsEnterpriseInvokeMetrics) {
  controller_->test_skill_.id = kTestSkillId;
  controller_->test_skill_.source =
      sync_pb::SkillSource::SKILL_SOURCE_ENTERPRISE;
  controller_->test_skill_.prompt = "Test Prompt";

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(2);

  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/true);

  controller_->test_skill_.source =
      sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_ENTERPRISE;
  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/true);

  histogram_tester_.ExpectBucketCount("Skills.Invoke.Action",
                                      SkillsInvokeAction::kEnterprise, 1);
  histogram_tester_.ExpectBucketCount(
      "Skills.Invoke.Action", SkillsInvokeAction::kDerivedFromEnterprise, 1);
  histogram_tester_.ExpectUniqueSample("Skills.Invoke.Result",
                                       SkillsInvokeResult::kSuccess, 2);
}

TEST_F(SkillsUiTabControllerTest, InvokeSkill_SkillNotFound_LogsMetric) {
  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*mock_glic_keyed_service, Invoke(testing::_)).Times(0);

  controller_->InvokeSkill("some_deleted_skill_id", "", "",
                           /*auto_submit=*/true);

  histogram_tester_.ExpectUniqueSample(
      "Skills.Invoke.Result", skills::SkillsInvokeResult::kSkillNotFound, 1);
}

TEST_F(SkillsUiTabControllerTest, SendPrompt_CallsInvokeWithAutoSubmit) {
  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .WillOnce([](glic::InvokeWithAutoSubmitPasskey,
                   const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_EQ(options.prompts.size(), 1u);
        EXPECT_EQ(options.prompts[0], "Test Prompt");
        EXPECT_EQ(options.GetInvocationSource(),
                  glic::mojom::InvocationSource::kSkills);
        EXPECT_TRUE(std::holds_alternative<glic::DefaultConversation>(
            options.target.conversation));
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->SendPrompt("Test Prompt", /*new_conversation=*/false);
}

TEST_F(SkillsUiTabControllerTest,
       ShowDialog_DoesNotLogOpenedWhenModalCannotBeShown) {
  EXPECT_CALL(mock_tab_, CanShowModalUI()).WillOnce(Return(true));
  EXPECT_CALL(mock_tab_, GetContents()).WillOnce(Return(nullptr));

  Skill test_skill("", "skill_name", "icon", "Test Prompt");
  controller_->ShowDialog(std::move(test_skill),
                          SkillsDialogEntryPoint::kWebClientPrefilled,
                          mojom::SkillsDialogType::kAdd, nullptr);

  EXPECT_FALSE(controller_->IsShowing());
  EXPECT_FALSE(controller_->GetCurrentSkillForTesting().has_value());
  histogram_tester_.ExpectTotalCount(
      "Skills.Dialog.Creation.WebClient.Prefilled.Action", 0);
}

class SkillsUiTabControllerV2Test : public SkillsUiTabControllerTest {
 public:
  SkillsUiTabControllerV2Test()
      : SkillsUiTabControllerTest(
            {features::kSkillsEnabled, features::kSkillsWebViewV2Enabled},
            {}) {}
};

TEST_F(SkillsUiTabControllerV2Test,
       InvokeSkill_SkipsPrompt_WhenAutoSubmitTrue) {
  controller_->test_skill_.id = kTestSkillId;
  controller_->test_skill_.prompt = "Test Prompt";

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service, Invoke(testing::_)).Times(0);
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .WillOnce([](glic::InvokeWithAutoSubmitPasskey,
                   const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_EQ(options.skill_id, kTestSkillId);
        EXPECT_TRUE(options.prompts.empty());
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/true);
}

TEST_F(SkillsUiTabControllerV2Test,
       InvokeSkill_CallsInvoke_WhenAutoSubmitFalse) {
  controller_->test_skill_.id = kTestSkillId;
  controller_->test_skill_.prompt = "Test Prompt";

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*mock_glic_keyed_service, Invoke(testing::_))
      .WillOnce([](const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_EQ(options.skill_id, kTestSkillId);
        EXPECT_TRUE(options.prompts.empty());
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->InvokeSkill(kTestSkillId, "", "", /*auto_submit=*/false);
}

TEST_F(SkillsUiTabControllerV2Test, SendPrompt_CallsInvokeWithAutoSubmit) {
  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .WillOnce([](glic::InvokeWithAutoSubmitPasskey,
                   const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_EQ(options.prompts.size(), 1u);
        EXPECT_EQ(options.prompts[0], "Test Prompt");
        EXPECT_EQ(options.GetInvocationSource(),
                  glic::mojom::InvocationSource::kSkills);
        EXPECT_TRUE(std::holds_alternative<glic::DefaultConversation>(
            options.target.conversation));
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->SendPrompt("Test Prompt", /*new_conversation=*/false);
}

TEST_F(SkillsUiTabControllerV2Test,
       SendPrompt_NewConversation_UsesNewConversationTarget) {
  // Even if a prior dialog left a stale `target_` set on the controller,
  // `new_conversation = true` must force `glic::NewConversation` rather than
  // reusing the stale target.
  controller_->SetTargetForTesting(std::make_unique<glic::Target>(
      mock_tab_, glic::ConversationId("existing_conversation_id")));

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .WillOnce([](glic::InvokeWithAutoSubmitPasskey,
                   const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_EQ(options.prompts.size(), 1u);
        EXPECT_EQ(options.prompts[0], "Create a skill");
        EXPECT_EQ(options.GetInvocationSource(),
                  glic::mojom::InvocationSource::kSkills);
        EXPECT_TRUE(std::holds_alternative<glic::NewConversation>(
            options.target.conversation));
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->SendPrompt("Create a skill", /*new_conversation=*/true);
}

TEST_F(SkillsUiTabControllerV2Test,
       SendPrompt_ExistingConversation_UsesStoredTargetWhenPresent) {
  controller_->SetTargetForTesting(std::make_unique<glic::Target>(
      mock_tab_, glic::ConversationId("dialog_conversation_id")));

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .WillOnce([](glic::InvokeWithAutoSubmitPasskey,
                   const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        const auto* conv =
            std::get_if<glic::ConversationId>(&options.target.conversation);
        EXPECT_NE(conv, nullptr);
        if (conv) {
          EXPECT_EQ(conv->conversation_id, "dialog_conversation_id");
        }
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->SendPrompt("Help me refine this skill",
                          /*new_conversation=*/false);
}

TEST_F(SkillsUiTabControllerV2Test, SendPrompt_NonSkillsPage_PinsOnBind) {
  EXPECT_CALL(mock_tab_, GetURL())
      .WillOnce(Return(GURL("https://example.com")));

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .WillOnce([](glic::InvokeWithAutoSubmitPasskey,
                   const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_TRUE(options.pin_on_bind);
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->SendPrompt("Test Prompt", /*new_conversation=*/false);
}

TEST_F(SkillsUiTabControllerV2Test, SendPrompt_SkillsPage_DoesNotPinOnBind) {
  EXPECT_CALL(mock_tab_, GetURL())
      .WillOnce(Return(GURL("chrome://skills/editor")));

  auto* mock_glic_keyed_service =
      static_cast<glic::MockGlicKeyedService*>(controller_->GetGlicService());
  EXPECT_CALL(*mock_glic_keyed_service,
              InvokeWithAutoSubmit(testing::_, testing::_))
      .WillOnce([](glic::InvokeWithAutoSubmitPasskey,
                   const glic::GlicInvokeOptions& options)
                    -> base::WeakPtr<glic::GlicInstance> {
        EXPECT_FALSE(options.pin_on_bind);
        return base::WeakPtr<glic::GlicInstance>();
      });

  controller_->SendPrompt("Help me refine this skill",
                          /*new_conversation=*/false);
}

}  // namespace skills
