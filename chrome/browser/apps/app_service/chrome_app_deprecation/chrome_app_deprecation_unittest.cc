// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/apps/app_service/chrome_app_deprecation/chrome_app_deprecation.h"

#include <memory>
#include <string_view>

#include "ash/constants/ash_pref_names.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/current_thread.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/version.h"
#include "chrome/browser/apps/app_service/chrome_app_deprecation/proto/chrome_app_deprecation.pb.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "components/prefs/pref_service.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "extensions/test/test_extension_dir.h"

using extensions::ChromeTestExtensionLoader;
using extensions::Extension;
using extensions::ExtensionBuilder;
using extensions::ExtensionRegistry;
using extensions::TestExtensionDir;
using extensions::mojom::ManifestLocation;

namespace apps::chrome_app_deprecation {

constexpr std::string_view kHistogram =
    "Apps.AppLaunch.ChromeAppsDeprecationCheck";

class ChromeAppDeprecationTest : public extensions::ExtensionServiceTestBase {
 protected:
  void SetUp() override {
    ExtensionServiceTestBase::SetUp();

    InitializeEmptyExtensionService();

    app_ = InstallTestApp(profile());
    ASSERT_TRUE(app_);
    ASSERT_TRUE(registrar()->IsExtensionEnabled(app_->id()));

    AssignComponentUpdaterAllowlistsForTesting(
        base::Version("0.0.0"), ChromeAppDeprecation::DynamicAllowlists());
  }

  void TearDown() override {
    app_.reset();

    ExtensionServiceTestBase::TearDown();
  }

  scoped_refptr<const Extension> InstallTestApp(
      Profile* profile,
      ManifestLocation location = ManifestLocation::kUnpacked) {
    // Build a simple Chrome App.
    base::DictValue manifest =
        base::DictValue()
            .Set("name", "Test app")
            .Set("version", "1.0.0")
            .Set("manifest_version", 3)
            .Set("description", "an extension")
            .Set("app", base::DictValue().Set(
                            "launch",
                            base::DictValue().Set("local_path", "test.html")));

    TestExtensionDir good_extension_dir;
    good_extension_dir.WriteManifest(manifest);

    ChromeTestExtensionLoader loader(profile);
    if (location == ManifestLocation::kUnpacked) {
      loader.set_pack_extension(false);
    } else {
      loader.set_pack_extension(true);
      loader.set_location(location);
    }
    return loader.LoadExtension(good_extension_dir.UnpackedPath());
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  scoped_refptr<const Extension> app_;

  base::HistogramTester histogram_tester_;
};

TEST_F(ChromeAppDeprecationTest, ScopedAllowlist) {
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  ScopedSkipSystemDialogForTesting skip_system_dialog;

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  {
    ScopedAddAppToAllowlistForTesting allowlist(app_->id());

    EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
              DeprecationStatus::kLaunchAllowed);
  }

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);
}

TEST_F(ChromeAppDeprecationTest, DefaultFeatureFlag) {
  scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  ScopedSkipSystemDialogForTesting skip_system_dialog;

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kUserInstalledBlocked*/ 2, 1)));
}

TEST_F(ChromeAppDeprecationTest, DefaultFeatureFlagNotChromeApp) {
  scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation("Not a Chrome App id", profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kAllowedNotChromeApp*/ 11, 1)));
}

TEST_F(ChromeAppDeprecationTest, DisabledFeatureFlag) {
  scoped_feature_list_.InitAndDisableFeature(kAllowUserInstalledChromeApps);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  ScopedSkipSystemDialogForTesting skip_system_dialog;
  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kUserInstalledBlocked*/ 2, 1)));
}

TEST_F(ChromeAppDeprecationTest, DisabledFeatureFlagNotChromeApp) {
  scoped_feature_list_.InitAndDisableFeature(kAllowUserInstalledChromeApps);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation("Not a Chrome App id", profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kAllowedNotChromeApp*/ 11, 1)));
}

TEST_F(ChromeAppDeprecationTest, EnabledFeatureFlag) {
  scoped_feature_list_.InitAndEnableFeature(kAllowUserInstalledChromeApps);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kUserInstalledAllowedByFlag*/ 0, 1)));
}

TEST_F(ChromeAppDeprecationTest, EnabledFeatureFlagNotChromeApp) {
  scoped_feature_list_.InitAndEnableFeature(kAllowUserInstalledChromeApps);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation("Not a Chrome App id", profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kAllowedNotChromeApp*/ 11, 1)));
}

class ChromeAppDeprecationAdminInstalledTest : public ChromeAppDeprecationTest {
 protected:
  void SetUp() override {
    ChromeAppDeprecationTest::SetUp();

    app_ = InstallTestApp(profile(), ManifestLocation::kExternalPolicy);
    ASSERT_TRUE(app_);
    ASSERT_TRUE(registrar()->IsExtensionEnabled(app_->id()));
  }
};

TEST_F(ChromeAppDeprecationAdminInstalledTest, DefaultFeatureFlag) {
  scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));

  ScopedSkipSystemDialogForTesting skip_system_dialog;
  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kManagedBlocked*/ 10, 1)));
}

TEST_F(ChromeAppDeprecationAdminInstalledTest, DisabledFeatureFlag) {
  scoped_feature_list_.InitAndDisableFeature(kAllowAdminInstalledChromeApps);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));

  ScopedSkipSystemDialogForTesting skip_system_dialog;
  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kManagedBlocked*/ 10, 1)));
}

TEST_F(ChromeAppDeprecationAdminInstalledTest, EnabledFeatureFlag) {
  scoped_feature_list_.InitAndEnableFeature(kAllowAdminInstalledChromeApps);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kManagedAllowedByFlag*/ 7, 1)));
}

TEST_F(ChromeAppDeprecationAdminInstalledTest,
       DisabledFeatureFlagDefaultPolicy) {
  scoped_feature_list_.InitAndDisableFeature(kAllowAdminInstalledChromeApps);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));
  ASSERT_FALSE(profile()->GetPrefs()->GetBoolean(
      ash::prefs::kAdminInstalledChromeAppsForceAllowed));

  ScopedSkipSystemDialogForTesting skip_system_dialog;
  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kManagedBlocked*/ 10, 1)));
}

TEST_F(ChromeAppDeprecationAdminInstalledTest,
       DisabledFeatureFlagEnabledPolicy) {
  scoped_feature_list_.InitAndDisableFeature(kAllowAdminInstalledChromeApps);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));

  profile()->GetPrefs()->SetBoolean(
      ash::prefs::kAdminInstalledChromeAppsForceAllowed, true);
  ASSERT_TRUE(profile()->GetPrefs()->GetBoolean(
      ash::prefs::kAdminInstalledChromeAppsForceAllowed));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kManagedAllowedByAdminPolicy*/ 9, 1)));
}

TEST_F(ChromeAppDeprecationAdminInstalledTest, EnabledFeatureFlagAndPolicy) {
  scoped_feature_list_.InitAndEnableFeature(kAllowAdminInstalledChromeApps);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));

  profile()->GetPrefs()->SetBoolean(
      ash::prefs::kAdminInstalledChromeAppsForceAllowed, true);
  ASSERT_TRUE(profile()->GetPrefs()->GetBoolean(
      ash::prefs::kAdminInstalledChromeAppsForceAllowed));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kManagedAllowedByAdminPolicy*/ 9, 1)));
}

class ChromeAppDeprecationKioskTest : public ChromeAppDeprecationTest {
 protected:
  void SetUp() override {
    ChromeAppDeprecationTest::SetUp();

    SetKioskSessionForTesting(true);
  }

  void TearDown() override {
    SetKioskSessionForTesting(false);

    ChromeAppDeprecationTest::TearDown();
  }
};

TEST_F(ChromeAppDeprecationKioskTest, DefaultFeatureFlag) {
  scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kKioskModeBlocked*/ 6, 1)));
}

TEST_F(ChromeAppDeprecationKioskTest, DisabledFeatureFlag) {
  scoped_feature_list_.InitAndDisableFeature(kAllowChromeAppsInKioskSessions);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kKioskModeBlocked*/ 6, 1)));
}

TEST_F(ChromeAppDeprecationKioskTest, EnabledFeatureFlag) {
  scoped_feature_list_.InitAndEnableFeature(kAllowChromeAppsInKioskSessions);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kKioskModeAllowedByFlag*/ 3, 1)));
}

TEST_F(ChromeAppDeprecationKioskTest, DisabledFeatureFlagDefaultPolicy) {
  scoped_feature_list_.InitAndDisableFeature(kAllowChromeAppsInKioskSessions);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));
  ASSERT_FALSE(profile()->GetPrefs()->GetBoolean(
      ash::prefs::kKioskChromeAppsForceAllowed));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kKioskModeBlocked*/ 6, 1)));
}

TEST_F(ChromeAppDeprecationKioskTest, DisabledFeatureFlagEnabledPolicy) {
  scoped_feature_list_.InitAndDisableFeature(kAllowChromeAppsInKioskSessions);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));

  profile()->GetPrefs()->SetBoolean(ash::prefs::kKioskChromeAppsForceAllowed,
                                    true);
  ASSERT_TRUE(profile()->GetPrefs()->GetBoolean(
      ash::prefs::kKioskChromeAppsForceAllowed));

  ScopedSkipSystemDialogForTesting skip_system_dialog;
  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchBlocked);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kKioskModeBlockedButAllowedByAdminPolicy*/
          14, 1)));
}

TEST_F(ChromeAppDeprecationKioskTest, EnabledFeatureFlagAndPolicy) {
  scoped_feature_list_.InitAndEnableFeature(kAllowChromeAppsInKioskSessions);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));

  profile()->GetPrefs()->SetBoolean(ash::prefs::kKioskChromeAppsForceAllowed,
                                    true);
  ASSERT_TRUE(profile()->GetPrefs()->GetBoolean(
      ash::prefs::kKioskChromeAppsForceAllowed));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kKioskModeAllowedByAdminPolicy*/ 5, 1)));
}

class ChromeAppDeprecationUserInstalledAllowlistTest
    : public ChromeAppDeprecationTest {
 protected:
  void SetUp() override {
    ChromeAppDeprecationTest::SetUp();

    allowlist_ =
        std::make_unique<ScopedAddAppToAllowlistForTesting>(app_->id());
  }

 private:
  std::unique_ptr<ScopedAddAppToAllowlistForTesting> allowlist_;
};

TEST_F(ChromeAppDeprecationUserInstalledAllowlistTest, DefaultFeatureFlag) {
  scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1, 1)));
}

TEST_F(ChromeAppDeprecationUserInstalledAllowlistTest, DisabledFeatureFlag) {
  scoped_feature_list_.InitAndDisableFeature(kAllowUserInstalledChromeApps);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1, 1)));
}

TEST_F(ChromeAppDeprecationUserInstalledAllowlistTest, EnabledFeatureFlag) {
  scoped_feature_list_.InitAndEnableFeature(kAllowUserInstalledChromeApps);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowUserInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1, 1)));
}

class ChromeAppDeprecationKioskAllowlistTest
    : public ChromeAppDeprecationKioskTest {
 protected:
  void SetUp() override {
    ChromeAppDeprecationKioskTest::SetUp();

    allowlist_ =
        std::make_unique<ScopedAddAppToAllowlistForTesting>(app_->id());
  }

  void TearDown() override {
    allowlist_.reset();

    ChromeAppDeprecationKioskTest::TearDown();
  }

 private:
  std::unique_ptr<ScopedAddAppToAllowlistForTesting> allowlist_;
};

TEST_F(ChromeAppDeprecationKioskAllowlistTest, DefaultFeatureFlag) {
  scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kKioskModeAllowedByAllowlist*/ 4, 1)));
}

TEST_F(ChromeAppDeprecationKioskAllowlistTest, DisabledFeatureFlag) {
  scoped_feature_list_.InitAndDisableFeature(kAllowChromeAppsInKioskSessions);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kKioskModeAllowedByAllowlist*/ 4, 1)));
}

TEST_F(ChromeAppDeprecationKioskAllowlistTest, EnabledFeatureFlag) {
  scoped_feature_list_.InitAndEnableFeature(kAllowChromeAppsInKioskSessions);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowChromeAppsInKioskSessions));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kKioskModeAllowedByAllowlist*/ 4, 1)));
}

class ChromeAppDeprecationAdminInstalledAllowlistTest
    : public ChromeAppDeprecationAdminInstalledTest {
 protected:
  void SetUp() override {
    ChromeAppDeprecationAdminInstalledTest::SetUp();

    allowlist_ =
        std::make_unique<ScopedAddAppToAllowlistForTesting>(app_->id());
  }

  void TearDown() override {
    allowlist_.reset();

    ChromeAppDeprecationAdminInstalledTest::TearDown();
  }

 private:
  std::unique_ptr<ScopedAddAppToAllowlistForTesting> allowlist_;
};

TEST_F(ChromeAppDeprecationAdminInstalledAllowlistTest, DefaultFeatureFlag) {
  scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kManagedAllowedByAllowlist*/ 8, 1)));
}

TEST_F(ChromeAppDeprecationAdminInstalledAllowlistTest, DisabledFeatureFlag) {
  scoped_feature_list_.InitAndDisableFeature(kAllowAdminInstalledChromeApps);
  ASSERT_FALSE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kManagedAllowedByAllowlist*/ 8, 1)));
}

TEST_F(ChromeAppDeprecationAdminInstalledAllowlistTest, EnabledFeatureFlag) {
  scoped_feature_list_.InitAndEnableFeature(kAllowAdminInstalledChromeApps);
  ASSERT_TRUE(base::FeatureList::IsEnabled(kAllowAdminInstalledChromeApps));

  EXPECT_EQ(HandleDeprecation(app_->id(), profile()),
            DeprecationStatus::kLaunchAllowed);

  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kManagedAllowedByAllowlist*/ 8, 1)));
}

class ChromeAppDeprecationComponentUpdaterAllowlistTest
    : public ChromeAppDeprecationTest {
 protected:
  void SetUp() override {
    ChromeAppDeprecationTest::SetUp();

    admin_app_ = InstallTestApp(profile(), ManifestLocation::kExternalPolicy);
    ASSERT_TRUE(admin_app_);
    ASSERT_TRUE(registrar()->IsExtensionEnabled(admin_app_->id()));

    // Disable all deprecation feature flags.
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{kAllowUserInstalledChromeApps,
                               kAllowChromeAppsInKioskSessions,
                               kAllowAdminInstalledChromeApps});
  }

  void TearDown() override {
    admin_app_.reset();

    // This remains set across multiple tests.
    SetKioskSessionForTesting(false);

    ChromeAppDeprecationTest::TearDown();
  }

  scoped_refptr<const Extension> admin_app_;
};

TEST_F(ChromeAppDeprecationComponentUpdaterAllowlistTest, LoadCommonAllowlist) {
  ChromeAppDeprecation::DynamicAllowlists allowlists;
  allowlists.mutable_common_allowlist()->Add(std::string(app_->id()));
  allowlists.mutable_common_allowlist()->Add(std::string(admin_app_->id()));

  AssignComponentUpdaterAllowlistsForTesting(base::Version("1.0.0"),
                                             allowlists);

  EXPECT_EQ(DeprecationStatus::kLaunchAllowed,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1, 1)));

  EXPECT_EQ(DeprecationStatus::kLaunchAllowed,
            HandleDeprecation(admin_app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(
          base::Bucket(
              /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1,
              1),
          base::Bucket(
              /*DeprecationCheckOutcome::kManagedAllowedByAllowlist*/ 8, 1)));

  SetKioskSessionForTesting(true);
  EXPECT_EQ(DeprecationStatus::kLaunchAllowed,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(
          base::Bucket(
              /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1,
              1),
          base::Bucket(
              /*DeprecationCheckOutcome::kKioskModeAllowedByAllowlist*/ 4, 1),
          base::Bucket(
              /*DeprecationCheckOutcome::kManagedAllowedByAllowlist*/ 8, 1)));
}

TEST_F(ChromeAppDeprecationComponentUpdaterAllowlistTest,
       LoadUserInstalledAllowlist) {
  ChromeAppDeprecation::DynamicAllowlists allowlists;
  allowlists.mutable_user_installed_allowlist()->Add(std::string(app_->id()));
  allowlists.mutable_user_installed_allowlist()->Add(
      std::string(admin_app_->id()));

  AssignComponentUpdaterAllowlistsForTesting(base::Version("1.0.0"),
                                             allowlists);
  ScopedSkipSystemDialogForTesting skip_system_dialog;

  EXPECT_EQ(DeprecationStatus::kLaunchAllowed,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1, 1)));

  EXPECT_EQ(DeprecationStatus::kLaunchBlocked,
            HandleDeprecation(admin_app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(
          base::Bucket(
              /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1,
              1),
          base::Bucket(
              /*DeprecationCheckOutcome::kManagedBlocked*/ 10, 1)));

  SetKioskSessionForTesting(true);
  EXPECT_EQ(DeprecationStatus::kLaunchBlocked,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(
          base::Bucket(
              /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1,
              1),
          base::Bucket(
              /*DeprecationCheckOutcome::kKioskModeBlocked*/ 6, 1),
          base::Bucket(
              /*DeprecationCheckOutcome::kManagedBlocked*/ 10, 1)));
}

TEST_F(ChromeAppDeprecationComponentUpdaterAllowlistTest, LoadKioskAllowlist) {
  ChromeAppDeprecation::DynamicAllowlists allowlists;
  allowlists.mutable_kiosk_session_allowlist()->Add(std::string(app_->id()));
  allowlists.mutable_kiosk_session_allowlist()->Add(
      std::string(admin_app_->id()));

  AssignComponentUpdaterAllowlistsForTesting(base::Version("1.0.0"),
                                             allowlists);
  ScopedSkipSystemDialogForTesting skip_system_dialog;
  EXPECT_EQ(DeprecationStatus::kLaunchBlocked,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
              BucketsAre(base::Bucket(
                  /*DeprecationCheckOutcome::kUserInstalledBlocked*/ 2, 1)));

  EXPECT_EQ(DeprecationStatus::kLaunchBlocked,
            HandleDeprecation(admin_app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
                     /*DeprecationCheckOutcome::kUserInstalledBlocked*/ 2, 1),
                 base::Bucket(
                     /*DeprecationCheckOutcome::kManagedBlocked*/ 10, 1)));

  SetKioskSessionForTesting(true);
  EXPECT_EQ(DeprecationStatus::kLaunchAllowed,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(
          base::Bucket(
              /*DeprecationCheckOutcome::kUserInstalledBlocked*/ 2, 1),
          base::Bucket(
              /*DeprecationCheckOutcome::kKioskModeAllowedByAllowlist*/ 4, 1),
          base::Bucket(
              /*DeprecationCheckOutcome::kManagedBlocked*/ 10, 1)));
}

TEST_F(ChromeAppDeprecationComponentUpdaterAllowlistTest,
       LoadAllowlistFromFile) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("allowlist.pb");

  ChromeAppDeprecation::DynamicAllowlists allowlists;
  allowlists.mutable_common_allowlist()->Add(std::string(app_->id()));
  ASSERT_TRUE(base::WriteFile(file_path, allowlists.SerializeAsString()));

  g_load_component_updater_allowlists_complete_for_testing = false;
  LoadComponentUpdaterAllowlistsForTesting(base::Version("2.0.0"), file_path);
  ASSERT_TRUE(base::test::RunUntil(
      [] { return g_load_component_updater_allowlists_complete_for_testing; }));

  EXPECT_EQ(DeprecationStatus::kLaunchAllowed,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1, 1)));
}

TEST_F(ChromeAppDeprecationComponentUpdaterAllowlistTest,
       NewVersionsOverwriteOldAllowlists) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("allowlist.pb");
  ScopedSkipSystemDialogForTesting skip_system_dialog;

  ChromeAppDeprecation::DynamicAllowlists initial_allowlists;
  initial_allowlists.mutable_common_allowlist()->Add(std::string(app_->id()));

  AssignComponentUpdaterAllowlistsForTesting(base::Version("2.0.0"),
                                             initial_allowlists);

  EXPECT_EQ(DeprecationStatus::kLaunchAllowed,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(base::Bucket(
          /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1, 1)));

  ChromeAppDeprecation::DynamicAllowlists new_version_allowlists;
  new_version_allowlists.mutable_common_allowlist()->Add("not an app id");
  ASSERT_TRUE(
      base::WriteFile(file_path, new_version_allowlists.SerializeAsString()));

  g_load_component_updater_allowlists_complete_for_testing = false;
  LoadComponentUpdaterAllowlistsForTesting(base::Version("3.0.0"), file_path);
  ASSERT_TRUE(base::test::RunUntil(
      [] { return g_load_component_updater_allowlists_complete_for_testing; }));

  EXPECT_EQ(DeprecationStatus::kLaunchBlocked,
            HandleDeprecation(app_->id(), profile()));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kHistogram),
      BucketsAre(
          base::Bucket(
              /*DeprecationCheckOutcome::kUserInstalledBlocked*/ 2, 1),
          // Result of the initial call.
          base::Bucket(
              /*DeprecationCheckOutcome::kUserInstalledAllowedByAllowlist*/ 1,
              1)));
}

TEST_F(ChromeAppDeprecationComponentUpdaterAllowlistTest,
       LowerVersionsDoNotOverwriteHigherVersions) {
  ScopedSkipSystemDialogForTesting skip_system_dialog;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("allowlist.pb");

  {
    ChromeAppDeprecation::DynamicAllowlists allowlists;
    allowlists.mutable_common_allowlist()->Add("not an app_->id()");

    AssignComponentUpdaterAllowlistsForTesting(base::Version("3.0.0"),
                                               allowlists);

    EXPECT_EQ(DeprecationStatus::kLaunchBlocked,
              HandleDeprecation(app_->id(), profile()));
    EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
                BucketsAre(base::Bucket(
                    /*DeprecationCheckOutcome::kUserInstalledBlocked*/ 2, 1)));
  }

  {
    ChromeAppDeprecation::DynamicAllowlists allowlists;
    allowlists.mutable_common_allowlist()->Add(std::string(app_->id()));
    ASSERT_TRUE(base::WriteFile(file_path, allowlists.SerializeAsString()));

    g_load_component_updater_allowlists_complete_for_testing = false;
    LoadComponentUpdaterAllowlistsForTesting(base::Version("2.0.0"), file_path);
    ASSERT_TRUE(base::test::RunUntil([] {
      return g_load_component_updater_allowlists_complete_for_testing;
    }));

    EXPECT_EQ(DeprecationStatus::kLaunchBlocked,
              HandleDeprecation(app_->id(), profile()));
    EXPECT_THAT(histogram_tester_.GetAllSamples(kHistogram),
                BucketsAre(base::Bucket(
                    /*DeprecationCheckOutcome::kUserInstalledBlocked*/ 2, 2)));
  }
}

}  // namespace apps::chrome_app_deprecation
