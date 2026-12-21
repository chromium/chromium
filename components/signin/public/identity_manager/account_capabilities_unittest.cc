// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/identity_manager/account_capabilities.h"

#include "build/build_config.h"
#include "components/signin/internal/identity_manager/account_capabilities_constants.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "third_party/jni_zero/jni_zero.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace {
using testing::Contains;
using testing::Not;
}  // namespace

class AccountCapabilitiesTest : public testing::Test {};

TEST_F(AccountCapabilitiesTest, GetSupportedAccountCapabilityNames) {
  auto names = AccountCapabilities::GetSupportedAccountCapabilityNames();

  // Check one of the existing expected account capabilities.
  EXPECT_THAT(names, Contains(kCanUseModelExecutionFeaturesName));
}

TEST_F(AccountCapabilitiesTest, CanFetchFamilyMemberInfo) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_fetch_family_member_info(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_fetch_family_member_info(true);
  EXPECT_EQ(capabilities.can_fetch_family_member_info(),
            signin::Tribool::kTrue);

  mutator.set_can_fetch_family_member_info(false);
  EXPECT_EQ(capabilities.can_fetch_family_member_info(),
            signin::Tribool::kFalse);
}

#if !BUILDFLAG(IS_IOS)
TEST_F(AccountCapabilitiesTest, CanHaveEmailAddressDisplayed) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_have_email_address_displayed(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_have_email_address_displayed(true);
  EXPECT_EQ(capabilities.can_have_email_address_displayed(),
            signin::Tribool::kTrue);

  mutator.set_can_have_email_address_displayed(false);
  EXPECT_EQ(capabilities.can_have_email_address_displayed(),
            signin::Tribool::kFalse);
}
#endif  // !BUILDFLAG(IS_IOS)

#if !BUILDFLAG(IS_ANDROID)
TEST_F(AccountCapabilitiesTest, CanMakeChromeSearchEngineChoiceScreenChoice) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_make_chrome_search_engine_choice_screen_choice(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_make_chrome_search_engine_choice_screen_choice(true);
  EXPECT_EQ(capabilities.can_make_chrome_search_engine_choice_screen_choice(),
            signin::Tribool::kTrue);

  mutator.set_can_make_chrome_search_engine_choice_screen_choice(false);
  EXPECT_EQ(capabilities.can_make_chrome_search_engine_choice_screen_choice(),
            signin::Tribool::kFalse);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(AccountCapabilitiesTest, CanOverrideAccountInfo) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_override_account_info(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_override_account_info(true);
  EXPECT_EQ(capabilities.can_override_account_info(), signin::Tribool::kTrue);

  mutator.set_can_override_account_info(false);
  EXPECT_EQ(capabilities.can_override_account_info(), signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest,
       CanShowHistorySyncOptInsWithoutMinorModeRestrictions) {
  AccountCapabilities capabilities;
  EXPECT_EQ(
      capabilities
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
      signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      true);
  EXPECT_EQ(
      capabilities
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
      signin::Tribool::kTrue);

  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      false);
  EXPECT_EQ(
      capabilities
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
      signin::Tribool::kFalse);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_IOS)
TEST_F(AccountCapabilitiesTest, CanSubmitFeedback) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_submit_feedback(), signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_submit_feedback(true);
  EXPECT_EQ(capabilities.can_submit_feedback(), signin::Tribool::kTrue);

  mutator.set_can_submit_feedback(false);
  EXPECT_EQ(capabilities.can_submit_feedback(), signin::Tribool::kFalse);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_IOS)
TEST_F(AccountCapabilitiesTest, CanSignInToChrome) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_sign_in_to_chrome(), signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_sign_in_to_chrome(true);
  EXPECT_EQ(capabilities.can_sign_in_to_chrome(), signin::Tribool::kTrue);

  mutator.set_can_sign_in_to_chrome(false);
  EXPECT_EQ(capabilities.can_sign_in_to_chrome(), signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, MustFetchAppleAgeRangeInChrome) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.must_fetch_apple_age_range_in_chrome(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_must_fetch_apple_age_range_in_chrome(true);
  EXPECT_EQ(capabilities.must_fetch_apple_age_range_in_chrome(),
            signin::Tribool::kTrue);

  mutator.set_must_fetch_apple_age_range_in_chrome(false);
  EXPECT_EQ(capabilities.must_fetch_apple_age_range_in_chrome(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, MustSkipAppleAgeRangeInChrome) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.must_skip_apple_age_range_in_chrome(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_must_skip_apple_age_range_in_chrome(true);
  EXPECT_EQ(capabilities.must_skip_apple_age_range_in_chrome(),
            signin::Tribool::kTrue);

  mutator.set_must_skip_apple_age_range_in_chrome(false);
  EXPECT_EQ(capabilities.must_skip_apple_age_range_in_chrome(),
            signin::Tribool::kFalse);
}
#endif  // BUILDFLAG(IS_IOS)

TEST_F(AccountCapabilitiesTest, IsOptedInToParentalSupervision) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.is_opted_in_to_parental_supervision(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_opted_in_to_parental_supervision(true);
  EXPECT_EQ(capabilities.is_opted_in_to_parental_supervision(),
            signin::Tribool::kTrue);

  mutator.set_is_opted_in_to_parental_supervision(false);
  EXPECT_EQ(capabilities.is_opted_in_to_parental_supervision(),
            signin::Tribool::kFalse);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountCapabilitiesTest, CanToggleAutoUpdates) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_toggle_auto_updates(), signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_toggle_auto_updates(true);
  EXPECT_EQ(capabilities.can_toggle_auto_updates(), signin::Tribool::kTrue);

  mutator.set_can_toggle_auto_updates(false);
  EXPECT_EQ(capabilities.can_toggle_auto_updates(), signin::Tribool::kFalse);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_IOS)
TEST_F(AccountCapabilitiesTest, CanUseDevToolsGenerativeAiFeatures) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_use_devtools_generative_ai_features(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_use_devtools_generative_ai_features(true);
  EXPECT_EQ(capabilities.can_use_devtools_generative_ai_features(),
            signin::Tribool::kTrue);

  mutator.set_can_use_devtools_generative_ai_features(false);
  EXPECT_EQ(capabilities.can_use_devtools_generative_ai_features(),
            signin::Tribool::kFalse);
}
#endif  // !BUILDFLAG(IS_IOS)

#if !BUILDFLAG(IS_IOS)
TEST_F(AccountCapabilitiesTest, CanUseEduFeatures) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_use_edu_features(), signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_use_edu_features(true);
  EXPECT_EQ(capabilities.can_use_edu_features(), signin::Tribool::kTrue);

  mutator.set_can_use_edu_features(false);
  EXPECT_EQ(capabilities.can_use_edu_features(), signin::Tribool::kFalse);
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(AccountCapabilitiesTest, CanUseMantaService) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_use_manta_service(), signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_use_manta_service(true);
  EXPECT_EQ(capabilities.can_use_manta_service(), signin::Tribool::kTrue);

  mutator.set_can_use_manta_service(false);
  EXPECT_EQ(capabilities.can_use_manta_service(), signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, CanUseModelExecutionFeatures) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_use_model_execution_features(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_use_model_execution_features(true);
  EXPECT_EQ(capabilities.can_use_model_execution_features(),
            signin::Tribool::kTrue);

  mutator.set_can_use_model_execution_features(false);
  EXPECT_EQ(capabilities.can_use_model_execution_features(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, IsAllowedForMachineLearning) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.is_allowed_for_machine_learning(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_allowed_for_machine_learning(true);
  EXPECT_EQ(capabilities.is_allowed_for_machine_learning(),
            signin::Tribool::kTrue);

  mutator.set_is_allowed_for_machine_learning(false);
  EXPECT_EQ(capabilities.is_allowed_for_machine_learning(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, IsSubjectToAccountLevelEnterprisePolicies) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.is_subject_to_account_level_enterprise_policies(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_subject_to_account_level_enterprise_policies(true);
  EXPECT_EQ(capabilities.is_subject_to_account_level_enterprise_policies(),
            signin::Tribool::kTrue);

  mutator.set_is_subject_to_account_level_enterprise_policies(false);
  EXPECT_EQ(capabilities.is_subject_to_account_level_enterprise_policies(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, IsSubjectToEnterpriseFeatures) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.is_subject_to_enterprise_features(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_subject_to_enterprise_features(true);
  EXPECT_EQ(capabilities.is_subject_to_enterprise_features(),
            signin::Tribool::kTrue);

  mutator.set_is_subject_to_enterprise_features(false);
  EXPECT_EQ(capabilities.is_subject_to_enterprise_features(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, IsSubjectToParentalControls) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.is_subject_to_parental_controls(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_subject_to_parental_controls(true);
  EXPECT_EQ(capabilities.is_subject_to_parental_controls(),
            signin::Tribool::kTrue);

  mutator.set_is_subject_to_parental_controls(false);
  EXPECT_EQ(capabilities.is_subject_to_parental_controls(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, IsSubjectToParentalControlsViaBundle) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.is_subject_to_parental_controls_via_bundle(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_subject_to_parental_controls_via_bundle(true);
  EXPECT_EQ(capabilities.is_subject_to_parental_controls_via_bundle(),
            signin::Tribool::kTrue);

  mutator.set_is_subject_to_parental_controls_via_bundle(false);
  EXPECT_EQ(capabilities.is_subject_to_parental_controls_via_bundle(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, ShouldBeAddressedInFeminineGrammaticalGender) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.should_be_addressed_in_feminine_grammatical_gender(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_should_be_addressed_in_feminine_grammatical_gender(true);
  EXPECT_EQ(capabilities.should_be_addressed_in_feminine_grammatical_gender(),
            signin::Tribool::kTrue);

  mutator.set_should_be_addressed_in_feminine_grammatical_gender(false);
  EXPECT_EQ(capabilities.should_be_addressed_in_feminine_grammatical_gender(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, ShouldBeAddressedInMasculineGrammaticalGender) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.should_be_addressed_in_masculine_grammatical_gender(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_should_be_addressed_in_masculine_grammatical_gender(true);
  EXPECT_EQ(capabilities.should_be_addressed_in_masculine_grammatical_gender(),
            signin::Tribool::kTrue);

  mutator.set_should_be_addressed_in_masculine_grammatical_gender(false);
  EXPECT_EQ(capabilities.should_be_addressed_in_masculine_grammatical_gender(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, ShouldBeAddressedInNeuterGrammaticalGender) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.should_be_addressed_in_neuter_grammatical_gender(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_should_be_addressed_in_neuter_grammatical_gender(true);
  EXPECT_EQ(capabilities.should_be_addressed_in_neuter_grammatical_gender(),
            signin::Tribool::kTrue);

  mutator.set_should_be_addressed_in_neuter_grammatical_gender(false);
  EXPECT_EQ(capabilities.should_be_addressed_in_neuter_grammatical_gender(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, CanUseSpeakerLabelInRecorderApp) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_use_speaker_label_in_recorder_app(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_use_speaker_label_in_recorder_app(true);
  EXPECT_EQ(capabilities.can_use_speaker_label_in_recorder_app(),
            signin::Tribool::kTrue);

  mutator.set_can_use_speaker_label_in_recorder_app(false);
  EXPECT_EQ(capabilities.can_use_speaker_label_in_recorder_app(),
            signin::Tribool::kFalse);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountCapabilitiesTest, CanUseGenerativeAiInRecorderApp) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_use_generative_ai_in_recorder_app(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_use_generative_ai_in_recorder_app(true);
  EXPECT_EQ(capabilities.can_use_generative_ai_in_recorder_app(),
            signin::Tribool::kTrue);

  mutator.set_can_use_generative_ai_in_recorder_app(false);
  EXPECT_EQ(capabilities.can_use_generative_ai_in_recorder_app(),
            signin::Tribool::kFalse);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountCapabilitiesTest, CanUseGenerativeAiPhotoEditing) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_use_generative_ai_photo_editing(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_use_generative_ai_photo_editing(true);
  EXPECT_EQ(capabilities.can_use_generative_ai_photo_editing(),
            signin::Tribool::kTrue);

  mutator.set_can_use_generative_ai_photo_editing(false);
  EXPECT_EQ(capabilities.can_use_generative_ai_photo_editing(),
            signin::Tribool::kFalse);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountCapabilitiesTest, CanUseGenerativeAi) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.can_use_chromeos_generative_ai(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_use_chromeos_generative_ai(true);
  EXPECT_EQ(capabilities.can_use_chromeos_generative_ai(),
            signin::Tribool::kTrue);

  mutator.set_can_use_chromeos_generative_ai(false);
  EXPECT_EQ(capabilities.can_use_chromeos_generative_ai(),
            signin::Tribool::kFalse);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(AccountCapabilitiesTest, IsSubjectToUniversalOptOut) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.is_subject_to_universal_opt_out(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_subject_to_universal_opt_out(true);
  EXPECT_EQ(capabilities.is_subject_to_universal_opt_out(),
            signin::Tribool::kTrue);

  mutator.set_is_subject_to_universal_opt_out(false);
  EXPECT_EQ(capabilities.is_subject_to_universal_opt_out(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, IsTrustedVaultPassphraseEligible) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.is_trusted_vault_passphrase_eligible(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_trusted_vault_passphrase_eligible(true);
  EXPECT_EQ(capabilities.is_trusted_vault_passphrase_eligible(),
            signin::Tribool::kTrue);

  mutator.set_is_trusted_vault_passphrase_eligible(false);
  EXPECT_EQ(capabilities.is_trusted_vault_passphrase_eligible(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest,
       MustShowEquallyWeightedButtonsForPrivatePassesInAutofill) {
  AccountCapabilities capabilities;
  EXPECT_EQ(
      capabilities
          .must_show_equally_weighted_buttons_for_private_passes_in_autofill(),
      signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_must_show_equally_weighted_buttons_for_private_passes_in_autofill(
      true);
  EXPECT_EQ(
      capabilities
          .must_show_equally_weighted_buttons_for_private_passes_in_autofill(),
      signin::Tribool::kTrue);

  mutator.set_must_show_equally_weighted_buttons_for_private_passes_in_autofill(
      false);
  EXPECT_EQ(
      capabilities
          .must_show_equally_weighted_buttons_for_private_passes_in_autofill(),
      signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, SupportsWalletPrivatePassesInAutofill) {
  AccountCapabilities capabilities;
  EXPECT_EQ(capabilities.supports_wallet_private_passes_in_autofill(),
            signin::Tribool::kUnknown);

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_supports_wallet_private_passes_in_autofill(true);
  EXPECT_EQ(capabilities.supports_wallet_private_passes_in_autofill(),
            signin::Tribool::kTrue);

  mutator.set_supports_wallet_private_passes_in_autofill(false);
  EXPECT_EQ(capabilities.supports_wallet_private_passes_in_autofill(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, AreAnyCapabilitiesKnown_Empty) {
  AccountCapabilities capabilities;
  EXPECT_FALSE(capabilities.AreAnyCapabilitiesKnown());
}

TEST_F(AccountCapabilitiesTest, AreAnyCapabilitiesKnown_PartiallyFilled) {
  AccountCapabilities capabilities;

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      true);
  EXPECT_TRUE(capabilities.AreAnyCapabilitiesKnown());
}

TEST_F(AccountCapabilitiesTest, AreAllCapabilitiesKnown_Empty) {
  AccountCapabilities capabilities;
  EXPECT_FALSE(capabilities.AreAllCapabilitiesKnown());
}

TEST_F(AccountCapabilitiesTest, AreAllCapabilitiesKnown_PartiallyFilled) {
  AccountCapabilities capabilities;

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      true);
  EXPECT_FALSE(capabilities.AreAllCapabilitiesKnown());
}

TEST_F(AccountCapabilitiesTest, AreAllCapabilitiesKnown_Filled) {
  AccountCapabilities capabilities;

  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.SetAllSupportedCapabilities(true);
  EXPECT_TRUE(capabilities.AreAllCapabilitiesKnown());
}

TEST_F(AccountCapabilitiesTest, UpdateWith_UnknownToKnown) {
  AccountCapabilities capabilities;

  AccountCapabilities other;
  AccountCapabilitiesTestMutator mutator(&other);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      true);

  EXPECT_TRUE(capabilities.UpdateWith(other));
  EXPECT_EQ(
      signin::Tribool::kTrue,
      capabilities
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions());
}

TEST_F(AccountCapabilitiesTest, UpdateWith_KnownToUnknown) {
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      true);

  AccountCapabilities other;

  EXPECT_FALSE(capabilities.UpdateWith(other));
  EXPECT_EQ(
      signin::Tribool::kTrue,
      capabilities
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions());
}

TEST_F(AccountCapabilitiesTest, UpdateWith_OverwriteKnown) {
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      true);

  AccountCapabilities other;
  AccountCapabilitiesTestMutator other_mutator(&other);
  other_mutator
      .set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(false);

  EXPECT_TRUE(capabilities.UpdateWith(other));
  EXPECT_EQ(
      signin::Tribool::kFalse,
      capabilities
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions());
}

TEST_F(AccountCapabilitiesTest, Equality) {
  AccountCapabilities capabilities_1;
  AccountCapabilities capabilities_2;
  EXPECT_EQ(capabilities_1, capabilities_2);

  AccountCapabilitiesTestMutator mutator_1(&capabilities_1);
  mutator_1.set_can_fetch_family_member_info(true);
  // Different fetched capability map.
  EXPECT_NE(capabilities_1, capabilities_2);

  AccountCapabilitiesTestMutator mutator_2(&capabilities_2);
  mutator_2.set_can_fetch_family_member_info(true);
  // Identical fetched capabilities.
  EXPECT_EQ(capabilities_1, capabilities_2);

  // Set override in one but not the other.
  mutator_1.SetCapabilityOverride(
      kCanShowHistorySyncOptInsWithoutMinorModeRestrictionsCapabilityName,
      signin::Tribool::kTrue);
  EXPECT_NE(capabilities_1, capabilities_2);

  // Set different override in other.
  mutator_2.SetCapabilityOverride(
      kCanShowHistorySyncOptInsWithoutMinorModeRestrictionsCapabilityName,
      signin::Tribool::kFalse);
  EXPECT_NE(capabilities_1, capabilities_2);

  // Set identical override in other.
  mutator_2.SetCapabilityOverride(
      kCanShowHistorySyncOptInsWithoutMinorModeRestrictionsCapabilityName,
      signin::Tribool::kTrue);
  EXPECT_EQ(capabilities_1, capabilities_2);

  // Having the same effective capability state but one with overrides and one
  // with fetched map values should not be equal.
  AccountCapabilities capabilities_a;
  AccountCapabilities capabilities_b;
  AccountCapabilitiesTestMutator mutator_a(&capabilities_a);
  mutator_a.set_can_fetch_family_member_info(true);

  AccountCapabilitiesTestMutator mutator_b(&capabilities_b);
  mutator_b.SetCapabilityOverride(kCanFetchFamilyMemberInfoCapabilityName,
                                  signin::Tribool::kTrue);

  // Effective capability for both is Tribool::kTrue, but fetched capabilities
  // and overrides differ, so they are not equal.
  EXPECT_NE(capabilities_a, capabilities_b);
}

TEST_F(AccountCapabilitiesTest, CapabilityOverrides) {
  AccountCapabilities capabilities;
  EXPECT_TRUE(capabilities.GetCapabilityOverrides().empty());

  capabilities.SetCapabilityOverride(
      kCanShowHistorySyncOptInsWithoutMinorModeRestrictionsCapabilityName,
      signin::Tribool::kTrue);
  capabilities.SetCapabilityOverride(kCanFetchFamilyMemberInfoCapabilityName,
                                     signin::Tribool::kFalse);

  // Check the overrides are returned on GetCapabilityOverrides().
  base::flat_map<std::string, signin::Tribool> expected_overrides = {
      {kCanShowHistorySyncOptInsWithoutMinorModeRestrictionsCapabilityName,
       signin::Tribool::kTrue},
      {kCanFetchFamilyMemberInfoCapabilityName, signin::Tribool::kFalse}};
  EXPECT_EQ(capabilities.GetCapabilityOverrides(), expected_overrides);

  // Check that reading the capability returns the overridden value.
  EXPECT_EQ(
      capabilities
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
      signin::Tribool::kTrue);
  EXPECT_EQ(capabilities.can_fetch_family_member_info(),
            signin::Tribool::kFalse);

  // Clear override
  capabilities.SetCapabilityOverride(
      kCanShowHistorySyncOptInsWithoutMinorModeRestrictionsCapabilityName,
      std::nullopt);
  expected_overrides = {
      {kCanFetchFamilyMemberInfoCapabilityName, signin::Tribool::kFalse}};
  EXPECT_EQ(capabilities.GetCapabilityOverrides(), expected_overrides);

  // Check that reading the capability returns the non-overridden value.
  EXPECT_EQ(
      capabilities
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
      signin::Tribool::kUnknown);
  EXPECT_EQ(capabilities.can_fetch_family_member_info(),
            signin::Tribool::kFalse);
}

TEST_F(AccountCapabilitiesTest, CapabilityOverridesPrecedence) {
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);

  // 1. Configures an override.
  mutator.SetCapabilityOverride(kCanFetchFamilyMemberInfoCapabilityName,
                                signin::Tribool::kTrue);

  // 2. Simulates receiving a different value for the same capability from the
  // server.
  mutator.set_can_fetch_family_member_info(false);

  // 3. Checks that capability still has the overridden value, and not the one
  // received later from the server.
  EXPECT_EQ(capabilities.can_fetch_family_member_info(),
            signin::Tribool::kTrue);
}

#if BUILDFLAG(IS_ANDROID)

TEST_F(AccountCapabilitiesTest, ConversionWithJNI_TriboolTrue) {
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      true);

  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JAccountCapabilities> java_capabilities =
      capabilities.ConvertToJavaAccountCapabilities(env);
  AccountCapabilities converted_back =
      AccountCapabilities::ConvertFromJavaAccountCapabilities(
          env, java_capabilities);

  EXPECT_EQ(capabilities, converted_back);
}

TEST_F(AccountCapabilitiesTest, ConversionWithJNI_TriboolFalse) {
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_show_history_sync_opt_ins_without_minor_mode_restrictions(
      false);

  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JAccountCapabilities> java_capabilities =
      capabilities.ConvertToJavaAccountCapabilities(env);
  AccountCapabilities converted_back =
      AccountCapabilities::ConvertFromJavaAccountCapabilities(
          env, java_capabilities);

  EXPECT_EQ(capabilities, converted_back);
}

TEST_F(AccountCapabilitiesTest, ConversionWithJNI_TriboolUnknown) {
  AccountCapabilities capabilities;

  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<JAccountCapabilities> java_capabilities =
      capabilities.ConvertToJavaAccountCapabilities(env);
  AccountCapabilities converted_back =
      AccountCapabilities::ConvertFromJavaAccountCapabilities(
          env, java_capabilities);

  EXPECT_EQ(capabilities, converted_back);
}

#endif
