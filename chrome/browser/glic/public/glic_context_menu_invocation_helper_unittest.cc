// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_context_menu_invocation_helper.h"

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service_factory.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#endif

namespace glic {

class GlicContextMenuInvocationHelperUnittest : public testing::Test {
 public:
  void SetUp() override {
    TestingProfileManager* testing_profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);

    TestingProfile::TestingFactories testing_factories =
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories();

    profile_ = testing_profile_manager->CreateTestingProfile(
        "test-profile", std::move(testing_factories));

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_);

    GlicKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile_, base::BindRepeating(
                      &GlicContextMenuInvocationHelperUnittest::CreateService,
                      base::Unretained(this)));

    // Create the service so mock_service_ is not null.
    GlicKeyedServiceFactory::GetGlicKeyedService(profile_, /*create=*/true);
  }

  void TearDown() override {
    identity_test_env_adaptor_.reset();
    profile_ = nullptr;
    mock_service_ = nullptr;
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
  }

  std::unique_ptr<KeyedService> CreateService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto service = std::make_unique<MockGlicKeyedService>(
        context, IdentityManagerFactory::GetForProfile(profile),
        TestingBrowserProcess::GetGlobal()->profile_manager(),
        &glic_profile_manager_,
        ContextualCueingServiceFactory::GetForProfile(profile),
        actor::ActorKeyedServiceFactory::GetActorKeyedService(profile));
    mock_service_ = service.get();
    return service;
  }

 protected:
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler enabler_;
  raw_ptr<TestingProfile> profile_;
  GlicProfileManager glic_profile_manager_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<MockGlicKeyedService> mock_service_ = nullptr;
  base::test::ScopedFeatureList feature_list_;
};

// Matcher to check if GlicInvokeOptions has a specific tab as target and
// specific fre_override.
MATCHER_P(TargetTabAndFreOverride, expected, "") {
  auto [expected_tab, expected_fre_override] = expected;
  if (!std::holds_alternative<tabs::TabHandle>(arg.target.surface)) {
    return false;
  }
  return std::get<tabs::TabHandle>(arg.target.surface).Get() == expected_tab &&
         arg.fre_override == expected_fre_override;
}

inline auto TargetTabAndFreOverride(
    tabs::TabInterface* expected_tab,
    glic::mojom::FreOverride expected_fre_override) {
  return TargetTabAndFreOverride(
      std::make_pair(expected_tab, expected_fre_override));
}

TEST_F(GlicContextMenuInvocationHelperUnittest, HandleClickStandard) {
  feature_list_.InitWithFeatures({features::kGlic, features::kGlicContextMenu},
                                 {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  EXPECT_CALL(
      *mock_service_,
      Invoke(testing::AllOf(
          TargetTabAndFreOverride(&mock_tab,
                                  glic::mojom::FreOverride::kTrustFirstClick),
          testing::Property(
              &GlicInvokeOptions::GetInvocationSource,
              glic::mojom::InvocationSource::kWebContentsContextMenuPage))))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(&mock_tab);
}

TEST_F(GlicContextMenuInvocationHelperUnittest,
       HandleClickWithTextSelectionMenuDisabledReportsTextSelection) {
  feature_list_.InitWithFeatures({features::kGlic, features::kGlicContextMenu},
                                 {features::kGlicTextSelectionContextMenu});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  EXPECT_CALL(*mock_service_,
              Invoke(testing::AllOf(
                  testing::Property(&GlicInvokeOptions::GetInvocationSource,
                                    glic::mojom::InvocationSource::
                                        kWebContentsContextMenuTextSelection),
                  testing::Field(&GlicInvokeOptions::additional_context,
                                 testing::Eq(std::nullopt)))))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(
      &mock_tab, u"Selected text to ask Gemini");
}

TEST_F(GlicContextMenuInvocationHelperUnittest, HandleClickArm1) {
  feature_list_.InitWithFeaturesAndParameters(
      {{features::kGlic, {}},
       {features::kGlicContextMenu,
        {{features::kGlicContextMenuVariantParam, "arm1"}}}},
      {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  EXPECT_CALL(*mock_service_,
              Invoke(TargetTabAndFreOverride(
                  &mock_tab, glic::mojom::FreOverride::kTrustFirstInline)))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(&mock_tab);
}

TEST_F(GlicContextMenuInvocationHelperUnittest, HandleClickArm2) {
  feature_list_.InitWithFeaturesAndParameters(
      {{features::kGlic, {}},
       {features::kGlicContextMenu,
        {{features::kGlicContextMenuVariantParam, "arm2"}}}},
      {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  EXPECT_CALL(*mock_service_,
              InvokeWithAutoSubmit(
                  testing::_,
                  TargetTabAndFreOverride(
                      &mock_tab, glic::mojom::FreOverride::kTrustFirstInline)))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(&mock_tab);
}

TEST_F(GlicContextMenuInvocationHelperUnittest, HandleClickArm3) {
  feature_list_.InitWithFeaturesAndParameters(
      {{features::kGlic, {}},
       {features::kGlicContextMenu,
        {{features::kGlicContextMenuVariantParam, "arm3"}}}},
      {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  EXPECT_CALL(*mock_service_,
              Invoke(TargetTabAndFreOverride(
                  &mock_tab, glic::mojom::FreOverride::kTrustFirstClick)))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(&mock_tab);
}

TEST_F(GlicContextMenuInvocationHelperUnittest, HandleClickDisabled) {
  // Disable the feature.
  feature_list_.InitWithFeatures({}, {features::kGlicContextMenu});

  // With the feature flag off the menu item would not be added at first place
  // but for completeness sake let's check that the command execution code also
  // returns early.
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  // Should NOT call Invoke.
  EXPECT_CALL(*mock_service_, Invoke(testing::_)).Times(0);
  EXPECT_CALL(*mock_service_, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(&mock_tab);
}

class GlicContextMenuInvocationHelperGeicUnittest
    : public GlicContextMenuInvocationHelperUnittest {
 protected:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

TEST_F(GlicContextMenuInvocationHelperGeicUnittest,
       HandleClickArm2IgnoredInGeic) {
  feature_list_.InitWithFeaturesAndParameters(
      {{features::kGlic, {}},
       {features::kGlicContextMenu,
        {{features::kGlicContextMenuVariantParam, "arm2"}}}},
      {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  EXPECT_CALL(*mock_service_, InvokeWithAutoSubmit(testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*mock_service_,
              Invoke(TargetTabAndFreOverride(
                  &mock_tab, glic::mojom::FreOverride::kTrustFirstClick)))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(&mock_tab);
}

#if !BUILDFLAG(IS_ANDROID)
namespace {

class FakePageContextEligibilityHelper
    : public tabs::PageContextEligibilityHelper {
 public:
  FakePageContextEligibilityHelper(
      tabs::TabInterface& tab,
      optimization_guide::PageContextEligibilityStatus status)
      : tabs::PageContextEligibilityHelper(tab), status_(status) {}
  optimization_guide::PageContextEligibilityStatus IsPageContextEligible()
      const override {
    return status_;
  }

 private:
  const optimization_guide::PageContextEligibilityStatus status_;
};

}  // namespace

TEST_F(GlicContextMenuInvocationHelperUnittest,
       HandleClickWithIneligiblePageReportsTextSelection) {
  feature_list_.InitWithFeatures({features::kGlic, features::kGlicContextMenu,
                                  features::kGlicTextSelectionContextMenu},
                                 {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  FakePageContextEligibilityHelper fake_helper(
      mock_tab, optimization_guide::PageContextEligibilityStatus::kNotEligible);

  EXPECT_CALL(*mock_service_,
              Invoke(testing::AllOf(
                  testing::Property(&GlicInvokeOptions::GetInvocationSource,
                                    glic::mojom::InvocationSource::
                                        kWebContentsContextMenuTextSelection),
                  testing::Field(&GlicInvokeOptions::additional_context,
                                 testing::Eq(std::nullopt)))))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(
      &mock_tab, u"Selected text to ask Gemini");
}

TEST_F(GlicContextMenuInvocationHelperUnittest,
       HandleClickWithTextSelectionDefaultTrustFirst) {
  feature_list_.InitWithFeatures({features::kGlic, features::kGlicContextMenu,
                                  features::kGlicTextSelectionContextMenu},
                                 {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  FakePageContextEligibilityHelper fake_helper(
      mock_tab, optimization_guide::PageContextEligibilityStatus::kEligible);

  EXPECT_CALL(*mock_service_,
              Invoke(testing::AllOf(
                  TargetTabAndFreOverride(
                      &mock_tab, glic::mojom::FreOverride::kTrustFirstClick),
                  testing::Property(&GlicInvokeOptions::GetInvocationSource,
                                    glic::mojom::InvocationSource::
                                        kWebContentsContextMenuTextSelection))))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(
      &mock_tab, u"Selected text to ask Gemini");
}

// The context menu attaches the trimmed selection in full, with a clipboard
// policy check against the frame it came from.
TEST_F(GlicContextMenuInvocationHelperUnittest,
       HandleClickWithTextSelectionAttachesFullText) {
  feature_list_.InitWithFeatures({features::kGlic, features::kGlicContextMenu,
                                  features::kGlicTextSelectionContextMenu},
                                 {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  FakePageContextEligibilityHelper fake_helper(
      mock_tab, optimization_guide::PageContextEligibilityStatus::kEligible);

  const std::u16string long_text(200, u'a');
  const content::GlobalRenderFrameHostId rfh_id(1, 2);
  std::optional<AdditionalTabContext> attached;
  EXPECT_CALL(*mock_service_, Invoke)
      .WillOnce([&attached](GlicInvokeOptions options) {
        attached = std::move(options.additional_context);
        return GlicInvocationHandle();
      });
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(
      &mock_tab, u"  " + long_text + u"\n", rfh_id);

  ASSERT_TRUE(attached.has_value());
  EXPECT_EQ(attached->policy_check, PolicyCheck::kClipboard);
  EXPECT_EQ(attached->source_rfh_id, rfh_id);
  EXPECT_EQ(attached->context->source,
            mojom::AdditionalContextSource::kTextSelection);
  EXPECT_EQ(ExtractSelectedText(*attached->context), long_text);
}

TEST_F(GlicContextMenuInvocationHelperUnittest,
       HandleClickWithTextSelectionMessageFirst) {
  feature_list_.InitWithFeaturesAndParameters(
      {{features::kGlic, {}},
       {features::kGlicContextMenu, {}},
       {features::kGlicTextSelectionContextMenu,
        {{features::kGlicTextSelectionContextMenuMessageFirstFreParam,
          "true"}}}},
      {});

  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  FakePageContextEligibilityHelper fake_helper(
      mock_tab, optimization_guide::PageContextEligibilityStatus::kEligible);

  EXPECT_CALL(*mock_service_,
              Invoke(TargetTabAndFreOverride(
                  &mock_tab, glic::mojom::FreOverride::kTrustFirstInline)))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(
      &mock_tab, u"Selected text to ask Gemini");
}

// Enables auto-submit without the message-first FRE.
class GlicContextMenuInvocationHelperTextSelectionAutoSubmitUnittest
    : public GlicContextMenuInvocationHelperUnittest {
 public:
  GlicContextMenuInvocationHelperTextSelectionAutoSubmitUnittest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlic, {}},
         {features::kGlicContextMenu, {}},
         {features::kGlicTextSelectionContextMenu,
          {{features::kGlicTextSelectionContextMenuAutoSubmitParam, "true"}}}},
        {});
  }
};

TEST_F(GlicContextMenuInvocationHelperTextSelectionAutoSubmitUnittest,
       HandleClickAutoSubmitsDefaultPrompt) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  FakePageContextEligibilityHelper fake_helper(
      mock_tab, optimization_guide::PageContextEligibilityStatus::kEligible);

  EXPECT_CALL(*mock_service_, Invoke(testing::_)).Times(0);
  EXPECT_CALL(
      *mock_service_,
      InvokeWithAutoSubmit(
          testing::_,
          testing::AllOf(
              TargetTabAndFreOverride(
                  &mock_tab, glic::mojom::FreOverride::kTrustFirstClick),
              testing::Field(
                  &GlicInvokeOptions::prompts,
                  testing::ElementsAre(l10n_util::GetStringUTF8(
                      IDS_GLIC_SELECTION_AUTO_SEND_PROMPT_TELL_ME))))))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(
      &mock_tab, u"Selected text to ask Gemini");
}

// Enables auto-submit together with the message-first FRE.
class GlicContextMenuInvocationHelperTextSelectionAutoSubmitMessageFirstUnittest
    : public GlicContextMenuInvocationHelperUnittest {
 public:
  GlicContextMenuInvocationHelperTextSelectionAutoSubmitMessageFirstUnittest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlic, {}},
         {features::kGlicContextMenu, {}},
         {features::kGlicTextSelectionContextMenu,
          {{features::kGlicTextSelectionContextMenuMessageFirstFreParam,
            "true"},
           {features::kGlicTextSelectionContextMenuAutoSubmitParam, "true"}}}},
        {});
  }
};

TEST_F(
    GlicContextMenuInvocationHelperTextSelectionAutoSubmitMessageFirstUnittest,
    HandleClickAutoSubmitsWithInlineFre) {
  tabs::MockTabInterface mock_tab;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile_.get()));
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents.get()));

  FakePageContextEligibilityHelper fake_helper(
      mock_tab, optimization_guide::PageContextEligibilityStatus::kEligible);

  EXPECT_CALL(*mock_service_, Invoke(testing::_)).Times(0);
  EXPECT_CALL(
      *mock_service_,
      InvokeWithAutoSubmit(
          testing::_,
          testing::AllOf(
              TargetTabAndFreOverride(
                  &mock_tab, glic::mojom::FreOverride::kTrustFirstInline),
              testing::Field(
                  &GlicInvokeOptions::prompts,
                  testing::ElementsAre(l10n_util::GetStringUTF8(
                      IDS_GLIC_SELECTION_AUTO_SEND_PROMPT_TELL_ME))))))
      .Times(1);
  GlicContextMenuInvocationHelper::HandleContextualMenuClick(
      &mock_tab, u"Selected text to ask Gemini");
}
#endif

}  // namespace glic
