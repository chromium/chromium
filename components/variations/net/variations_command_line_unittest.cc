// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/net/variations_command_line.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <utility>

#include "base/base64.h"
#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_view_util.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_file_util.h"
#include "components/variations/field_trial_config/field_trial_util.h"
#include "components/variations/variations_switches.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "crypto/hpke.h"
#include "crypto/keypair.h"
#endif

namespace variations {
namespace {

BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kTestCountryEnabledInUs,
                                       base::FEATURE_ENABLED_FOR_COUNTRIES,
                                       "us");
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kTestCountryDisabledInUs,
                                       base::FEATURE_DISABLED_FOR_COUNTRIES,
                                       "us");

TEST(VariationsCommandLineTest, TestGetVariationsCommandLine) {
  std::string trial_list = "trial1/group1/*trial2/group2";
  std::string param_list = "trial1.group1:p1/v1/p2/2";
  std::string enable_feature_list = "feature1<trial1";
  std::string disable_feature_list = "feature2<trial2";

  auto base_feature_list = std::make_unique<base::FeatureList>();
  base_feature_list->SetVariationCountry("us");
  base::test::ScopedFeatureList country_feature_list;
  country_feature_list.InitWithFeatureList(std::move(base_feature_list));

  AssociateParamsFromString(param_list);
  base::FieldTrialList::CreateTrialsFromString(trial_list);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitFromCommandLine(enable_feature_list,
                                          disable_feature_list);

  std::string output = VariationsCommandLine::GetForCurrentProcess().ToString();
  EXPECT_NE(output.find(trial_list), std::string::npos);
  EXPECT_NE(output.find(param_list), std::string::npos);
  EXPECT_NE(output.find(enable_feature_list), std::string::npos);
  EXPECT_NE(output.find(disable_feature_list), std::string::npos);
  EXPECT_NE(output.find("--variations-override-country=\"us\""),
            std::string::npos);
}

TEST(VariationsCommandLineTest, WriteReadToString_Normal) {
  VariationsCommandLine vc1;
  vc1.field_trial_states = "trial1/group1/*trial2/group2";
  vc1.field_trial_params = "trial1.group1:p1/v1/p2/2";
  vc1.enable_features = "feature1<trial1";
  vc1.disable_features = "feature2<trial2";
  vc1.variation_country = "us";
  std::string content;
  ASSERT_TRUE(vc1.WriteToString(&content));
  auto optional_vc = VariationsCommandLine::ReadFromString(content);
  ASSERT_TRUE(optional_vc.has_value());
  ASSERT_EQ(vc1.field_trial_states, optional_vc->field_trial_states);
  ASSERT_EQ(vc1.field_trial_params, optional_vc->field_trial_params);
  ASSERT_EQ(vc1.enable_features, optional_vc->enable_features);
  ASSERT_EQ(vc1.disable_features, optional_vc->disable_features);
  ASSERT_EQ(vc1.variation_country, optional_vc->variation_country);

  // Legacy JSON without "variations-override-country" deserializes cleanly and
  // omits the switch when serialized back to command-line form.
  std::optional<VariationsCommandLine> legacy_vc =
      VariationsCommandLine::ReadFromString(
          R"({"enable-features":"F1","disable-features":"F2"})");
  ASSERT_TRUE(legacy_vc.has_value());
  EXPECT_TRUE(legacy_vc->variation_country.empty());
  EXPECT_EQ(legacy_vc->ToString().find(switches::kVariationsOverrideCountry),
            std::string::npos);
  base::CommandLine cmdline(base::CommandLine::NO_PROGRAM);
  legacy_vc->ApplyToCommandLine(cmdline);
  EXPECT_FALSE(cmdline.HasSwitch(switches::kVariationsOverrideCountry));
}

const char* TEST_VARIATIONS =
    R"({
"force-fieldtrials":"*A/B/*C/D",
"force-fieldtrial-params":"P1:P2",
"enable-features":"F1<F1,F2<F2",
"disable-features":"F3<F3,F4<F4",
"variations-override-country":"us"
})";

TEST(VariationsCommandLineTest, MaybeUnpackVariationsStateFile_Encoded) {
  base::FilePath fp = base::CreateUniqueTempDirectoryScopedToTest();
  base::FilePath temp_file;
  CreateAndOpenTemporaryFileInDir(fp, &temp_file);
  std::string encoded = base::Base64Encode(TEST_VARIATIONS);
  CHECK(base::WriteFile(temp_file, encoded));
  base::test::ScopedCommandLine scoped_cmdline;
  base::CommandLine* cmdline = scoped_cmdline.GetProcessCommandLine();
  cmdline->AppendSwitchPath(variations::switches::kVariationsStateFile,
                            temp_file);
  MaybeUnpackVariationsStateFile();

  ASSERT_TRUE(cmdline->HasSwitch(::switches::kForceFieldTrials));
  std::string value =
      cmdline->GetSwitchValueASCII(::switches::kForceFieldTrials);
  ASSERT_EQ(value, "*A/B/*C/D");

  ASSERT_TRUE(cmdline->HasSwitch(variations::switches::kForceFieldTrialParams));
  value = cmdline->GetSwitchValueASCII(
      variations::switches::kForceFieldTrialParams);
  ASSERT_EQ(value, "P1:P2");

  ASSERT_TRUE(cmdline->HasSwitch(::switches::kEnableFeatures));
  value = cmdline->GetSwitchValueASCII(::switches::kEnableFeatures);
  ASSERT_EQ(value, "F1<F1,F2<F2");

  ASSERT_TRUE(cmdline->HasSwitch(::switches::kDisableFeatures));
  value = cmdline->GetSwitchValueASCII(::switches::kDisableFeatures);
  ASSERT_EQ(value, "F3<F3,F4<F4");

  ASSERT_TRUE(
      cmdline->HasSwitch(variations::switches::kVariationsOverrideCountry));
  value = cmdline->GetSwitchValueASCII(
      variations::switches::kVariationsOverrideCountry);
  ASSERT_EQ(value, "us");

  ASSERT_FALSE(cmdline->HasSwitch(variations::switches::kVariationsStateFile));
}

TEST(VariationsCommandLineTest, MaybeUnpackVariationsStateFile_MixFieldTrial) {
  base::test::ScopedCommandLine scoped_cmdline;
  base::CommandLine* cmdline = scoped_cmdline.GetProcessCommandLine();
  cmdline->AppendSwitchASCII(variations::switches::kVariationsStateFile,
                             "file.txt");
  cmdline->AppendSwitchASCII(::switches::kForceFieldTrials, "fieldtrail");
  BASE_EXPECT_DEATH(MaybeUnpackVariationsStateFile(), "");
}

TEST(VariationsCommandLineTest,
     MaybeUnpackVariationsStateFile_MixVariationCountry) {
  base::test::ScopedCommandLine scoped_cmdline;
  base::CommandLine* cmdline = scoped_cmdline.GetProcessCommandLine();
  cmdline->AppendSwitchASCII(variations::switches::kVariationsStateFile,
                             "file.txt");
  cmdline->AppendSwitchASCII(variations::switches::kVariationsOverrideCountry,
                             "us");
  BASE_EXPECT_DEATH(MaybeUnpackVariationsStateFile(), "");
}

TEST(VariationsCommandLineTest,
     ApplyToFeatureAndFieldTrialList_VariationCountry) {
  {
    VariationsCommandLine vc;
    vc.variation_country = "us";
    auto feature_list = std::make_unique<base::FeatureList>();
    vc.ApplyToFeatureAndFieldTrialList(feature_list.get());
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));

    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestCountryEnabledInUs));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestCountryDisabledInUs));
  }

  // `GetForCommandLine()` round-trips --variations-override-country.
  {
    base::CommandLine cmdline(base::CommandLine::NO_PROGRAM);
    cmdline.AppendSwitchASCII(switches::kVariationsOverrideCountry, "us");
    VariationsCommandLine vc =
        VariationsCommandLine::GetForCommandLine(cmdline);
    EXPECT_EQ(vc.variation_country, "us");
  }

  // First caller wins when `ApplyToFeatureAndFieldTrialList()` is called twice
  // (e.g. command-line overrides applied before a persisted state file).
  {
    VariationsCommandLine cmdline_vc;
    cmdline_vc.variation_country = "us";
    VariationsCommandLine file_vc;
    file_vc.variation_country = "de";

    auto feature_list = std::make_unique<base::FeatureList>();
    cmdline_vc.ApplyToFeatureAndFieldTrialList(feature_list.get());
    file_vc.ApplyToFeatureAndFieldTrialList(feature_list.get());
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatureList(std::move(feature_list));

    EXPECT_TRUE(base::FeatureList::IsEnabled(kTestCountryEnabledInUs));
    EXPECT_FALSE(base::FeatureList::IsEnabled(kTestCountryDisabledInUs));
  }
}

TEST(VariationsCommandLineTest, MaybeUnpackVariationsStateFile_FileNonExist) {
  base::test::ScopedCommandLine scoped_cmdline;
  base::CommandLine* cmdline = scoped_cmdline.GetProcessCommandLine();
  cmdline->AppendSwitchASCII(variations::switches::kVariationsStateFile,
                             "non_exist_file");
  BASE_EXPECT_DEATH(MaybeUnpackVariationsStateFile(), "");
}

TEST(VariationsCommandLineTest,
     MaybeUnpackVariationsStateFile_Base64DecodeFail) {
  base::FilePath fp = base::CreateUniqueTempDirectoryScopedToTest();
  base::FilePath temp_file;
  CreateAndOpenTemporaryFileInDir(fp, &temp_file);
  CHECK(base::WriteFile(temp_file, "invalid base64 string"));
  base::test::ScopedCommandLine scoped_cmdline;
  base::CommandLine* cmdline = scoped_cmdline.GetProcessCommandLine();
  cmdline->AppendSwitchPath(variations::switches::kVariationsStateFile,
                            temp_file);
  BASE_EXPECT_DEATH(MaybeUnpackVariationsStateFile(), "");
}

TEST(VariationsCommandLineTest,
     MaybeUnpackVariationsStateFile_NonInJsonFormat) {
  base::FilePath fp = base::CreateUniqueTempDirectoryScopedToTest();
  base::FilePath temp_file;
  CreateAndOpenTemporaryFileInDir(fp, &temp_file);
  CHECK(base::WriteFile(temp_file, base::Base64Encode("invalid json string")));
  base::test::ScopedCommandLine scoped_cmdline;
  base::CommandLine* cmdline = scoped_cmdline.GetProcessCommandLine();
  cmdline->AppendSwitchPath(variations::switches::kVariationsStateFile,
                            temp_file);
  BASE_EXPECT_DEATH(MaybeUnpackVariationsStateFile(), "");
}

#if !BUILDFLAG(IS_CHROMEOS)
// This test verify the prod key can encrypt. But it doesn't check if the
// ciphertext can be decoded or not on the server side.
TEST(VariationsCommandLineTest, EncryptToString_ProdKey) {
  VariationsCommandLine vc;
  vc.field_trial_states = "trial1/group1/*trial2/group2";
  vc.field_trial_params = "trial1.group1:p1/v1/p2/2";
  vc.enable_features = "feature1<trial1";
  vc.disable_features = "feature2<trial2";
  std::vector<uint8_t> ciphertext;
  auto status = vc.EncryptToString(&ciphertext);
  EXPECT_EQ(status, VariationsStateEncryptionStatus::kSuccess);
}

// This test use a randomly generated public/private key pair and verify the
// ciphertext can be decoded.
// Note that in prod, the keyset was not generated in this way. So this test
// passing doesn't necessary mean that in prod the server can decrypt the
// reports.
TEST(VariationsCommandLineTest, EncryptToString_EncryptAndDecryptUsingTestKey) {
  const auto recipient = crypto::keypair::PrivateKey::GenerateX25519();
  const auto recipient_pub =
      crypto::keypair::PublicKey::FromPrivateKey(recipient);

  VariationsCommandLine vc;
  vc.field_trial_states = "trial1/group1/*trial2/group2";
  vc.field_trial_params = "trial1.group1:p1/v1/p2/2";
  vc.enable_features = "feature1<trial1";
  vc.disable_features = "feature2<trial2";
  std::vector<uint8_t> ciphertext;
  auto status = vc.EncryptToStringForTesting(&ciphertext, recipient_pub);
  EXPECT_EQ(status, VariationsStateEncryptionStatus::kSuccess);

  constexpr crypto::hpke::HpkeParams kParams = {
      .kem = crypto::hpke::KemType::kX25519HkdfSha256,
      .kdf = crypto::hpke::KdfType::kHkdfSha256,
      .aead = crypto::hpke::AeadType::kAes256Gcm,
  };
  const std::optional<std::vector<uint8_t>> result =
      crypto::hpke::Open(kParams, recipient, ciphertext, {}, {});

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(base::as_string_view(*result), vc.ToString());
}
#endif

}  // namespace
}  // namespace variations
