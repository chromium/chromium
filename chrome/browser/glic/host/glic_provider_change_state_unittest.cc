// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_provider_change_state.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/glic/public/glic_enabling.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_service_impl.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "testing/gmock/include/gmock/gmock.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

namespace glic {
namespace {

constexpr char kGeicUrl[] =
    "https://business.gemini.google/side-panel?configId=a";
// `prefs::kGlicProviderSwitchNoticeKnownProviderKey` for Gemini.
constexpr char kGeminiKey[] = "";

class GlicProviderChangeStateTest : public testing::Test {
 protected:
  GlicProviderChangeStateTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGeic, {{"geic-guest-url", kGeicUrl}}},
         {features::kGeicProviderSwitchNotice, {}},
         {features::kGeicProviderChangePrompt, {}}},
        {});
  }

  // Creates a profile that used `known_key`'s provider in a previous session,
  // and onboarded to both Gemini and Gemini Enterprise at `kGeicUrl`. It
  // latches to Gemini Enterprise at `kGeicUrl` unless a
  // `ScopedGlicProviderOverride` says otherwise.
  TestingProfile& StartUp(const std::string& known_key = kGeminiKey) {
    auto prefs =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    RegisterUserProfilePrefs(prefs->registry());
    prefs->SetString(prefs::kGlicProviderSwitchNoticeKnownProviderKey,
                     known_key);
    prefs->SetInteger(prefs::kGlicCompletedFre,
                      std::to_underlying(prefs::FreStatus::kCompleted));
    ScopedDictPrefUpdate(prefs.get(), geic::prefs::kGeicCompletedFre)
        ->Set(kGeicUrl,
              base::DictValue().Set(
                  "status",
                  std::to_underlying(geic::prefs::GeicFreStatus::kCompleted)));
    TestingProfile::Builder builder;
    // An onboarded profile is Glic-eligible, and would otherwise build
    // `GlicKeyedService`, which needs a `ProfileManager`.
    builder.AddTestingFactory(
        GlicKeyedServiceFactory::GetInstance(),
        BrowserContextKeyedServiceFactory::TestingFactory());
    builder.SetPrefService(std::move(prefs));
    profile_ = builder.Build();
    return *profile_;
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(GlicProviderChangeStateTest, NoticeWhenNoProviderChangeIsPending) {
  GlicProviderChangeState state(&StartUp());

  EXPECT_EQ(state.pending_provider_change(), GlicProviderChange::kNone);
  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kGeminiToGeic);
  EXPECT_TRUE(state.onboarded_to_latched_provider());
  EXPECT_TRUE(state.BlocksWebClient());
}

// The relaunch prompt takes priority over the notice.
TEST_F(GlicProviderChangeStateTest, PendingProviderChangeSuppressesNotice) {
  ScopedGlicProviderOverride gemini_latch(GlicProvider::kGemini);
  TestingProfile& profile = StartUp(/*known_key=*/kGeicUrl);
  ASSERT_EQ(GetProviderSwitchNotice(profile),
            GlicProviderChange::kGeicToGemini);

  GlicProviderChangeState state(&profile);

  EXPECT_EQ(state.pending_provider_change(), GlicProviderChange::kGeminiToGeic);
  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
  EXPECT_TRUE(state.BlocksWebClient());
}

// Acknowledging clears the notice without running the changed callbacks, since
// the caller already knows.
TEST_F(GlicProviderChangeStateTest, AcknowledgeClearsNotice) {
  GlicProviderChangeState state(&StartUp());
  ASSERT_EQ(state.provider_switch_notice(), GlicProviderChange::kGeminiToGeic);
  int changes = 0;
  base::CallbackListSubscription subscription =
      state.AddChangedCallback(base::BindLambdaForTesting([&] { ++changes; }));

  state.AcknowledgeProviderSwitchNotice();

  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
  EXPECT_FALSE(state.BlocksWebClient());
  EXPECT_EQ(changes, 0);
}

// Continuing from the notice in another instance clears it here too, and runs
// the changed callbacks.
TEST_F(GlicProviderChangeStateTest, AcknowledgeInOtherInstanceClearsNotice) {
  TestingProfile& profile = StartUp();
  GlicProviderChangeState state(&profile);
  GlicProviderChangeState other(&profile);
  ASSERT_EQ(state.provider_switch_notice(), GlicProviderChange::kGeminiToGeic);
  int changes = 0;
  base::CallbackListSubscription subscription =
      state.AddChangedCallback(base::BindLambdaForTesting([&] { ++changes; }));

  other.AcknowledgeProviderSwitchNotice();

  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
  EXPECT_EQ(changes, 1);
}

// A notice is never added to an existing instance.
TEST_F(GlicProviderChangeStateTest, NoNoticeAddedLater) {
  TestingProfile& profile = StartUp();
  GlicProviderChangeState first(&profile);
  first.AcknowledgeProviderSwitchNotice();
  GlicProviderChangeState state(&profile);
  ASSERT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);

  // Makes a notice due again.
  profile.GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, kGeminiKey);

  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
class GlicProviderChangeStateChoiceTest : public testing::Test {
 public:
  GlicProviderChangeStateChoiceTest() {
    feature_list_.InitWithFeatureStates(
        {{features::kGeic, true},
         {features::kGeicSidePanelAssistantChoice, true},
         {features::kGeicProviderSwitchNotice, true},
         {features::kGeicProviderChangePrompt, true}});
  }

  void SetUp() override {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
  }

  void TearDown() override {
    profile_.reset();
    policy_provider_.Shutdown();
  }

 protected:
  void SetMachinePolicy() {
    policy::PolicyMap policies;
    policies.Set(policy::key::kGeminiEnterpriseUrl,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(kGeicUrl), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

  void RemovePolicy() {
    policy_provider_.UpdateChromePolicy(policy::PolicyMap());
  }

  // Creates a personal profile with a machine-scoped `GeminiEnterpriseUrl`
  // policy and `selection`. It latches to Gemini Enterprise unless a
  // `ScopedGlicProviderOverride` says otherwise.
  TestingProfile& CreateProfile(
      prefs::AssistantSelection selection = prefs::AssistantSelection::kAuto) {
    SetMachinePolicy();
    base::CallbackListSubscription subscription =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindLambdaForTesting(
                    [selection](content::BrowserContext* context) {
                      PrefService* prefs =
                          Profile::FromBrowserContext(context)->GetPrefs();
                      prefs->SetString(prefs::kGlicGeminiEnterpriseUrl,
                                       kGeicUrl);
                      prefs->SetInteger(prefs::kGlicAssistantSelection,
                                        std::to_underlying(selection));
                    }));
    policy::PolicyServiceImpl::Providers providers = {&policy_provider_};
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        GlicKeyedServiceFactory::GetInstance(),
        BrowserContextKeyedServiceFactory::TestingFactory());
    builder.SetPolicyService(
        std::make_unique<policy::PolicyServiceImpl>(std::move(providers)));
    profile_ = builder.Build();
    // Makes the signed-out testing profile eligible for the provider it can
    // switch to.
    bypass_enablement_checks_.emplace();
    return *profile_;
  }

  int AssistantSelection(Profile& profile) {
    return profile.GetPrefs()->GetInteger(prefs::kGlicAssistantSelection);
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  std::unique_ptr<TestingProfile> profile_;
  std::optional<GlicEnabling::ScopedBypassEnablementChecksForTesting>
      bypass_enablement_checks_;
};

// Accepting when already latched to Gemini Enterprise clears the choice without
// requiring a relaunch.
TEST_F(GlicProviderChangeStateChoiceTest, AcceptWhenLatchedToGeicClearsChoice) {
  TestingProfile& profile = CreateProfile();
  GlicProviderChangeState state(&profile);
  ASSERT_EQ(state.assistant_choice(), AssistantChoiceState::kPrompt);
  EXPECT_EQ(state.pending_provider_change(), GlicProviderChange::kNone);
  EXPECT_TRUE(state.BlocksWebClient());
  int changes = 0;
  base::CallbackListSubscription subscription =
      state.AddChangedCallback(base::BindLambdaForTesting([&] { ++changes; }));

  state.AcceptAssistantChoice();

  EXPECT_EQ(AssistantSelection(profile),
            std::to_underlying(prefs::AssistantSelection::kEnterprise));
  EXPECT_EQ(state.assistant_choice(), AssistantChoiceState::kNone);
  EXPECT_FALSE(state.BlocksWebClient());
  EXPECT_EQ(changes, 1);
}

// Declining when latched to Gemini Enterprise moves to `kRelaunchToGemini`, and
// a new state created afterward suppresses `pending_provider_change()`.
TEST_F(GlicProviderChangeStateChoiceTest,
       DeclineWhenLatchedToGeicMovesToRelaunch) {
  TestingProfile& profile = CreateProfile();
  GlicProviderChangeState state(&profile);
  ASSERT_EQ(state.assistant_choice(), AssistantChoiceState::kPrompt);
  int changes = 0;
  base::CallbackListSubscription subscription =
      state.AddChangedCallback(base::BindLambdaForTesting([&] { ++changes; }));

  state.DeclineAssistantChoice();

  EXPECT_EQ(AssistantSelection(profile),
            std::to_underlying(prefs::AssistantSelection::kConsumer));
  EXPECT_EQ(state.assistant_choice(), AssistantChoiceState::kRelaunchToGemini);
  EXPECT_TRUE(state.BlocksWebClient());
  EXPECT_EQ(changes, 1);

  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(&profile),
            GlicProviderChange::kGeicToGemini);
  GlicProviderChangeState later(&profile);
  EXPECT_EQ(later.assistant_choice(), AssistantChoiceState::kRelaunchToGemini);
  EXPECT_EQ(later.pending_provider_change(), GlicProviderChange::kNone);
}

// When latched to consumer Gemini, the prompt and relaunch states suppress
// `pending_provider_change()`, and reverting the selection (e.g. in Settings)
// clears the relaunch state in both existing and newly opened instances.
TEST_F(GlicProviderChangeStateChoiceTest,
       AcceptWhenLatchedToGeminiAndUndoInSettings) {
  ScopedGlicProviderOverride gemini_latch(GlicProvider::kGemini);
  TestingProfile& profile = CreateProfile();
  ASSERT_EQ(GlicEnabling::GetPendingProviderChange(&profile),
            GlicProviderChange::kGeminiToGeic);

  GlicProviderChangeState state(&profile);
  ASSERT_EQ(state.assistant_choice(), AssistantChoiceState::kPrompt);
  EXPECT_EQ(state.pending_provider_change(), GlicProviderChange::kNone);
  int state_changes = 0;
  base::CallbackListSubscription state_sub = state.AddChangedCallback(
      base::BindLambdaForTesting([&] { ++state_changes; }));

  state.AcceptAssistantChoice();

  EXPECT_EQ(state.assistant_choice(),
            AssistantChoiceState::kRelaunchToGeminiEnterprise);
  EXPECT_EQ(state_changes, 1);

  GlicProviderChangeState later(&profile);
  EXPECT_EQ(later.assistant_choice(),
            AssistantChoiceState::kRelaunchToGeminiEnterprise);
  EXPECT_EQ(later.pending_provider_change(), GlicProviderChange::kNone);
  int later_changes = 0;
  base::CallbackListSubscription later_sub = later.AddChangedCallback(
      base::BindLambdaForTesting([&] { ++later_changes; }));

  // Reverting to consumer Gemini in Settings clears both states.
  profile.GetPrefs()->SetInteger(
      prefs::kGlicAssistantSelection,
      std::to_underlying(prefs::AssistantSelection::kConsumer));

  EXPECT_EQ(state.assistant_choice(), AssistantChoiceState::kNone);
  EXPECT_EQ(state_changes, 2);
  EXPECT_EQ(later.assistant_choice(), AssistantChoiceState::kNone);
  EXPECT_EQ(later_changes, 1);
}

// The assistant choice prompt takes priority over a due provider switch notice.
TEST_F(GlicProviderChangeStateChoiceTest,
       ChoiceSuppressesProviderSwitchNotice) {
  ScopedGlicProviderOverride gemini_latch(GlicProvider::kGemini);
  TestingProfile& profile = CreateProfile();
  profile.GetPrefs()->SetString(
      prefs::kGlicProviderSwitchNoticeKnownProviderKey, kGeicUrl);
  ASSERT_EQ(GetProviderSwitchNotice(profile),
            GlicProviderChange::kGeicToGemini);

  GlicProviderChangeState state(&profile);

  EXPECT_EQ(state.assistant_choice(), AssistantChoiceState::kPrompt);
  EXPECT_EQ(state.provider_switch_notice(), GlicProviderChange::kNone);
}

// Choosing in another instance updates this state and notifies its callbacks.
TEST_F(GlicProviderChangeStateChoiceTest, ChoiceSyncsAcrossInstances) {
  TestingProfile& profile = CreateProfile();
  GlicProviderChangeState state(&profile);
  GlicProviderChangeState other(&profile);
  ASSERT_EQ(state.assistant_choice(), AssistantChoiceState::kPrompt);
  int changes = 0;
  base::CallbackListSubscription subscription =
      state.AddChangedCallback(base::BindLambdaForTesting([&] { ++changes; }));

  other.DeclineAssistantChoice();

  EXPECT_EQ(state.assistant_choice(), AssistantChoiceState::kRelaunchToGemini);
  EXPECT_EQ(changes, 1);
}

// If the policy is removed while the prompt is up, both Accept and Decline drop
// the prompt instead of leaving it stuck.
TEST_F(GlicProviderChangeStateChoiceTest,
       AcceptAndDeclineDropPromptAfterPolicyRemoved) {
  TestingProfile& profile = CreateProfile();
  GlicProviderChangeState accept_state(&profile);
  GlicProviderChangeState decline_state(&profile);
  ASSERT_EQ(accept_state.assistant_choice(), AssistantChoiceState::kPrompt);
  ASSERT_EQ(decline_state.assistant_choice(), AssistantChoiceState::kPrompt);
  int accept_changes = 0;
  int decline_changes = 0;
  base::CallbackListSubscription accept_sub = accept_state.AddChangedCallback(
      base::BindLambdaForTesting([&] { ++accept_changes; }));
  base::CallbackListSubscription decline_sub = decline_state.AddChangedCallback(
      base::BindLambdaForTesting([&] { ++decline_changes; }));

  RemovePolicy();
  ASSERT_EQ(GetAssistantChoiceState(profile), AssistantChoiceState::kNone);

  accept_state.AcceptAssistantChoice();
  decline_state.DeclineAssistantChoice();

  EXPECT_EQ(accept_state.assistant_choice(), AssistantChoiceState::kNone);
  EXPECT_EQ(accept_changes, 1);
  EXPECT_EQ(decline_state.assistant_choice(), AssistantChoiceState::kNone);
  EXPECT_EQ(decline_changes, 1);
  EXPECT_EQ(AssistantSelection(profile),
            std::to_underlying(prefs::AssistantSelection::kAuto));
}

// A prompt is never added to an existing instance.
TEST_F(GlicProviderChangeStateChoiceTest, PromptNotAddedToExistingInstance) {
  TestingProfile& profile =
      CreateProfile(prefs::AssistantSelection::kEnterprise);
  GlicProviderChangeState state(&profile);
  ASSERT_EQ(state.assistant_choice(), AssistantChoiceState::kNone);

  profile.GetPrefs()->SetInteger(
      prefs::kGlicAssistantSelection,
      std::to_underlying(prefs::AssistantSelection::kAuto));

  EXPECT_EQ(state.assistant_choice(), AssistantChoiceState::kNone);
}

// Resetting the selection to `kAuto` while in a relaunch state clears the
// stale relaunch state rather than adding a prompt to an existing instance.
TEST_F(GlicProviderChangeStateChoiceTest,
       ResetToAutoDuringRelaunchClearsState) {
  TestingProfile& profile = CreateProfile();
  GlicProviderChangeState state(&profile);
  state.DeclineAssistantChoice();
  ASSERT_EQ(state.assistant_choice(), AssistantChoiceState::kRelaunchToGemini);
  int changes = 0;
  base::CallbackListSubscription subscription =
      state.AddChangedCallback(base::BindLambdaForTesting([&] { ++changes; }));

  profile.GetPrefs()->SetInteger(
      prefs::kGlicAssistantSelection,
      std::to_underlying(prefs::AssistantSelection::kAuto));

  EXPECT_EQ(state.assistant_choice(), AssistantChoiceState::kNone);
  EXPECT_EQ(changes, 1);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace glic
