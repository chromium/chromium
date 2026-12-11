// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/extensions/extension_settings_overridden_dialog.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "chrome/browser/extensions/simple_override_confirmation.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/extensions/search_override_stack.h"
#include "components/prefs/pref_service.h"
#include "extensions/browser/disable_reason.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/uninstall_reason.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/manifest.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

namespace simple_override_confirmation =
    extensions::simple_override_confirmation;
using DialogResult = SettingsOverriddenDialogController::DialogResult;
using extensions_features::kSearchEngineUnconditionalDialog;
using simple_override_confirmation::kExtensionSuppressSearchAck;
using simple_override_confirmation::kMarkedExistingSearchOverrideExtensions;

constexpr char kTestAcknowledgedPreference[] = "TestPreference";
constexpr char kTestDialogResultHistogramName[] = "TestHistogramName";
constexpr char kStackStateHistogramName[] =
    "Extensions.SettingsOverridden.SearchOverriddenDialogStackState";
constexpr char kChainLengthHistogramName[] =
    "Extensions.SettingsOverridden."
    "SearchOverriddenDialogUnacknowledgedChainLength";
constexpr char kDialogResultForChainOverDefaultHistogramName[] =
    "Extensions.SettingsOverridden.SearchOverriddenDialogResult."
    "UnacknowledgedChainOverNonExtensionDefault";

ExtensionSettingsOverriddenDialog::Params CreateTestDialogParams(
    const extensions::ExtensionId& controlling_id) {
  SettingsOverriddenDialogController::ShowParams show_params(
      u"Test Dialog Title", u"Test Dialog Body", nullptr);
  return {controlling_id, "Test Extension", kTestAcknowledgedPreference,
          kTestDialogResultHistogramName, std::move(show_params)};
}

}  // namespace

class ExtensionSettingsOverriddenDialogUnitTest
    : public extensions::ExtensionServiceTestBase {
 public:
  void SetUp() override {
    extensions::ExtensionServiceTestBase::SetUp();
    ExtensionServiceInitParams params;
    params.prefs_content = "";
    // Provide a search engine service so loading search-overriding extensions
    // on supported platforms has its required profile dependency.
    params.testing_factories.emplace_back(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    InitializeExtensionService(std::move(params));
  }

  // Adds a new extension with the given `name` and `location` to the profile.
  // If `include_extra_perms` is true, this also adds a simple permission to
  // the extension (so that it's not considered a "simple override").
  const extensions::Extension* AddExtension(
      const char* name = "alpha",
      extensions::mojom::ManifestLocation location =
          extensions::mojom::ManifestLocation::kInternal,
      bool include_extra_perms = true) {
    extensions::ExtensionBuilder builder(name);
    builder.SetLocation(location);
    if (include_extra_perms) {
      builder.AddAPIPermission("storage");
    }
    scoped_refptr<const extensions::Extension> extension = builder.Build();
    registrar()->AddExtension(extension);
    return extension.get();
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  // Adds and enables an extension declaring a search provider entry.
  const extensions::Extension* AddSearchOverrideExtension(
      const char* name,
      bool is_default = true,
      bool include_extra_perms = false,
      extensions::mojom::ManifestLocation location =
          extensions::mojom::ManifestLocation::kUnpacked) {
    base::DictValue search_provider =
        base::DictValue()
            .Set("name", name)
            .Set("keyword", name)
            .Set("search_url", "https://example.com/?q={searchTerms}")
            .Set("favicon_url", "https://example.com/favicon.ico")
            .Set("encoding", "UTF-8")
            .Set("is_default", is_default);

    extensions::ExtensionBuilder builder(name);
    builder.SetLocation(location);
    builder.SetManifestKey(
        "chrome_settings_overrides",
        base::DictValue().Set("search_provider", std::move(search_provider)));
    if (include_extra_perms) {
      builder.AddAPIPermission("storage");
    }
    scoped_refptr<const extensions::Extension> extension = builder.Build();
    registrar()->AddExtension(extension);
    EXPECT_TRUE(registry()->enabled_extensions().Contains(extension->id()));
    return extension.get();
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

  extensions::ExtensionPrefs* GetExtensionPrefs() {
    return extensions::ExtensionPrefs::Get(profile());
  }

  // Returns true if the extension with the given |id| has been marked as
  // acknowledged.
  bool IsExtensionAcknowledged(const extensions::ExtensionId& id) {
    bool acknowledged = false;
    return GetExtensionPrefs()->ReadPrefAsBoolean(
               id, kTestAcknowledgedPreference, &acknowledged) &&
           acknowledged;
  }
};

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       ShouldShowWithAControllingExtension) {
  const extensions::Extension* extension = AddExtension("fancy extension");

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_TRUE(controller.ShouldShow());

  ExtensionSettingsOverriddenDialog::ShowParams show_params =
      controller.GetShowParams();
  EXPECT_EQ(u"Test Dialog Title", show_params.dialog_title);
  EXPECT_EQ(u"Test Dialog Body", show_params.message);
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       WontShowForAnAcknowledgedExtension) {
  const extensions::Extension* extension = AddExtension();
  GetExtensionPrefs()->UpdateExtensionPref(
      extension->id(), kTestAcknowledgedPreference, base::Value(true));

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_FALSE(controller.ShouldShow());
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       WontShowForAnExtensionThatCantBeDisabled) {
  const extensions::Extension* policy_extension = AddExtension(
      "policy installed",
      extensions::mojom::ManifestLocation::kExternalPolicyDownload);

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(policy_extension->id()), *profile());
  EXPECT_FALSE(controller.ShouldShow());
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       ExtensionDisabledOnDialogRejection) {
  base::HistogramTester histogram_tester;
  const extensions::Extension* extension = AddExtension();

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_TRUE(controller.ShouldShow());
  controller.OnDialogWillBeShown();

  controller.HandleDialogResult(DialogResult::kChangeSettingsBack);
  histogram_tester.ExpectUniqueSample(kTestDialogResultHistogramName,
                                      DialogResult::kChangeSettingsBack, 1);

  EXPECT_TRUE(registry()->disabled_extensions().Contains(extension->id()));
  EXPECT_THAT(GetExtensionPrefs()->GetDisableReasons(extension->id()),
              testing::UnorderedElementsAre(
                  extensions::disable_reason::DISABLE_USER_ACTION));
  EXPECT_FALSE(IsExtensionAcknowledged(extension->id()));
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       ExtensionAcknowledgedOnDialogAcceptance) {
  base::HistogramTester histogram_tester;
  const extensions::Extension* extension = AddExtension();

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_TRUE(controller.ShouldShow());
  controller.OnDialogWillBeShown();

  controller.HandleDialogResult(DialogResult::kKeepNewSettings);
  histogram_tester.ExpectUniqueSample(kTestDialogResultHistogramName,
                                      DialogResult::kKeepNewSettings, 1);

  EXPECT_TRUE(registry()->enabled_extensions().Contains(extension->id()));
  EXPECT_TRUE(IsExtensionAcknowledged(extension->id()));
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       ExtensionIsNeitherDisabledNorAcknowledgedOnDialogDismissal) {
  base::HistogramTester histogram_tester;
  const extensions::Extension* extension = AddExtension();

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  controller.OnDialogWillBeShown();

  controller.HandleDialogResult(DialogResult::kDialogDismissed);
  histogram_tester.ExpectUniqueSample(kTestDialogResultHistogramName,
                                      DialogResult::kDialogDismissed, 1);

  EXPECT_TRUE(registry()->enabled_extensions().Contains(extension->id()));
  EXPECT_FALSE(IsExtensionAcknowledged(extension->id()));
}

TEST_F(
    ExtensionSettingsOverriddenDialogUnitTest,
    ExtensionIsNeitherDisabledNorAcknowledgedOnDialogCloseWithoutUserAction) {
  base::HistogramTester histogram_tester;
  const extensions::Extension* extension = AddExtension();

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  controller.OnDialogWillBeShown();

  controller.HandleDialogResult(DialogResult::kDialogClosedWithoutUserAction);
  histogram_tester.ExpectUniqueSample(
      kTestDialogResultHistogramName,
      DialogResult::kDialogClosedWithoutUserAction, 1);

  EXPECT_TRUE(registry()->enabled_extensions().Contains(extension->id()));
  EXPECT_FALSE(IsExtensionAcknowledged(extension->id()));
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       WontShowTwiceForTheSameExtensionInTheSameSession) {
  const extensions::Extension* extension = AddExtension();

  {
    ExtensionSettingsOverriddenDialog controller(
        CreateTestDialogParams(extension->id()), *profile());
    EXPECT_TRUE(controller.ShouldShow());
    controller.OnDialogWillBeShown();
    controller.HandleDialogResult(DialogResult::kDialogDismissed);
  }

  {
    // Since the dialog was already shown for this extension, it should not
    // display a second time.
    ExtensionSettingsOverriddenDialog controller(
        CreateTestDialogParams(extension->id()), *profile());
    EXPECT_FALSE(controller.ShouldShow());
  }
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       CanShowForDifferentExtensionsInTheSameSession) {
  const extensions::Extension* extension_one = AddExtension("one");

  {
    ExtensionSettingsOverriddenDialog controller(
        CreateTestDialogParams(extension_one->id()), *profile());
    EXPECT_TRUE(controller.ShouldShow());
    controller.OnDialogWillBeShown();
    controller.HandleDialogResult(DialogResult::kDialogDismissed);
  }

  const extensions::Extension* extension_two = AddExtension("two");
  {
    ExtensionSettingsOverriddenDialog controller(
        CreateTestDialogParams(extension_two->id()), *profile());
    EXPECT_TRUE(controller.ShouldShow());
  }
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       ExtensionRemovedWhileDialogShown) {
  const extensions::Extension* extension = AddExtension();

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_TRUE(controller.ShouldShow());
  controller.OnDialogWillBeShown();

  registrar()->UninstallExtension(
      extension->id(), extensions::UNINSTALL_REASON_FOR_TESTING, nullptr);

  controller.HandleDialogResult(DialogResult::kChangeSettingsBack);
}

// Tests that simple override extensions don't trigger the settings overridden
// dialog when the unconditional dialog feature is disabled.
TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideExtensionDoesntTriggerDialog) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kSearchEngineUnconditionalDialog);

  const extensions::Extension* extension =
      AddExtension("alpha", extensions::mojom::ManifestLocation::kInternal,
                   /*include_extra_perms=*/false);

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_FALSE(controller.ShouldShow());
  // The extension should not be acknowledged. The latter is important to
  // re-assess the extension in case it updates.
  EXPECT_FALSE(IsExtensionAcknowledged(extension->id()));
}

// Tests that the first simple-override extension installed on a clean profile
// after startup initialization triggers the dialog in both regular and
// off-the-record profiles.
TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideNewInstallationTriggersDialog) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kSearchEngineUnconditionalDialog);

  service()->Init();
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      kMarkedExistingSearchOverrideExtensions));

  const extensions::Extension* extension =
      AddExtension("simple_new", extensions::mojom::ManifestLocation::kInternal,
                   /*include_extra_perms=*/false);
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), extension->id()));

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_TRUE(controller.ShouldShow());

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ExtensionSettingsOverriddenDialog otr_controller(
      CreateTestDialogParams(extension->id()), *otr_profile);
  EXPECT_TRUE(otr_controller.ShouldShow());
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideSuppressedExtensionDoesntTriggerDialog) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kSearchEngineUnconditionalDialog);

  service()->Init();

  const extensions::Extension* extension =
      AddExtension("simple_old", extensions::mojom::ManifestLocation::kInternal,
                   /*include_extra_perms=*/false);
  GetExtensionPrefs()->UpdateExtensionPref(
      extension->id(), kExtensionSuppressSearchAck, base::Value(true));
  EXPECT_TRUE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), extension->id()));

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_FALSE(controller.ShouldShow());
  EXPECT_FALSE(IsExtensionAcknowledged(extension->id()));

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ExtensionSettingsOverriddenDialog otr_controller(
      CreateTestDialogParams(extension->id()), *otr_profile);
  EXPECT_FALSE(otr_controller.ShouldShow());
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideClearsMigrationPrefWhenDisabled) {
  PrefService* prefs = profile()->GetPrefs();
  prefs->SetBoolean(kMarkedExistingSearchOverrideExtensions, true);

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kSearchEngineUnconditionalDialog);
  service()->Init();

  EXPECT_FALSE(prefs->HasPrefPath(kMarkedExistingSearchOverrideExtensions));
  EXPECT_FALSE(prefs->GetBoolean(kMarkedExistingSearchOverrideExtensions));
}

// Checks that evaluating before the startup snapshot runs fails safe by
// suppressing the dialog without mutating suppression state.
TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideDoesNotWritePrefOrShowBeforeInit) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kSearchEngineUnconditionalDialog);

  const extensions::Extension* extension = AddExtension(
      "simple_no_init", extensions::mojom::ManifestLocation::kInternal,
      /*include_extra_perms=*/false);
  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_FALSE(controller.ShouldShow());
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
      kMarkedExistingSearchOverrideExtensions));
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), extension->id()));
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       NonSimpleOverrideAlwaysTriggersEvenWhenSuppressed) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kSearchEngineUnconditionalDialog);

  service()->Init();

  const extensions::Extension* extension =
      AddExtension("complex", extensions::mojom::ManifestLocation::kInternal,
                   /*include_extra_perms=*/true);
  // Suppression applies only while the extension remains a simple override.
  GetExtensionPrefs()->UpdateExtensionPref(
      extension->id(), kExtensionSuppressSearchAck, base::Value(true));

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_TRUE(controller.ShouldShow());
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideSnapshotIgnoresNonSearchExtensions) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kSearchEngineUnconditionalDialog);

  const extensions::Extension* unrelated =
      AddExtension("unrelated", extensions::mojom::ManifestLocation::kInternal,
                   /*include_extra_perms=*/false);

  simple_override_confirmation::MarkPreExistingExtensions(*profile());
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      kMarkedExistingSearchOverrideExtensions));
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), unrelated->id()));
}

// When extensions are disabled for a session (for example via command-line
// flags or policy), saved user extensions are omitted from the loaded registry.
// Verify the snapshot is deferred rather than latching completion on an empty
// registry and permanently missing pre-existing extensions on the next launch.
TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideSnapshotDeferredWhenExtensionsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kSearchEngineUnconditionalDialog);

  registrar()->set_extensions_enabled_for_test(false);
  service()->Init();
  EXPECT_FALSE(profile()->GetPrefs()->HasPrefPath(
      kMarkedExistingSearchOverrideExtensions));
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
      kMarkedExistingSearchOverrideExtensions));

  registrar()->set_extensions_enabled_for_test(true);
  service()->OnInstalledExtensionsLoadedForTest();
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      kMarkedExistingSearchOverrideExtensions));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// Verifies that the one-time snapshot marks only pre-existing non-component,
// default-search simple overrides (including temporarily disabled ones so they
// stay exempt if re-enabled), leaves user acknowledgment untouched, and does
// not mark extensions installed afterwards on subsequent runs.
TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideSnapshotMarksExistingSearchOverridesOnce) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kSearchEngineUnconditionalDialog);

  const extensions::Extension* first_enabled =
      AddSearchOverrideExtension("first_enabled");
  const extensions::Extension* first_disabled =
      AddSearchOverrideExtension("first_disabled");
  registrar()->DisableExtension(
      first_disabled->id(), {extensions::disable_reason::DISABLE_USER_ACTION});
  // Built-in component extensions are skipped so they do not accumulate
  // unnecessary suppression prefs.
  const extensions::Extension* component = AddSearchOverrideExtension(
      "component", /*is_default=*/true, /*include_extra_perms=*/false,
      extensions::mojom::ManifestLocation::kComponent);
  const extensions::Extension* non_default =
      AddSearchOverrideExtension("non_default", /*is_default=*/false);
  const extensions::Extension* non_simple = AddSearchOverrideExtension(
      "non_simple", /*is_default=*/true, /*include_extra_perms=*/true);
  const extensions::Extension* unrelated =
      AddExtension("unrelated", extensions::mojom::ManifestLocation::kInternal,
                   /*include_extra_perms=*/false);

  // Trigger the post-load hook directly because full startup initialization
  // requires an empty registry.
  service()->OnInstalledExtensionsLoadedForTest();
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      kMarkedExistingSearchOverrideExtensions));
  EXPECT_TRUE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), first_enabled->id()));
  EXPECT_TRUE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), first_disabled->id()));
  EXPECT_FALSE(IsExtensionAcknowledged(first_enabled->id()));
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), component->id()));
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), non_default->id()));
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), non_simple->id()));
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), unrelated->id()));

  ExtensionSettingsOverriddenDialog first_controller(
      CreateTestDialogParams(first_enabled->id()), *profile());
  EXPECT_FALSE(first_controller.ShouldShow());

  registrar()->EnableExtension(first_disabled->id());
  ExtensionSettingsOverriddenDialog disabled_controller(
      CreateTestDialogParams(first_disabled->id()), *profile());
  EXPECT_FALSE(disabled_controller.ShouldShow());

  // Extensions installed after the snapshot are not marked, even on subsequent
  // runs.
  const extensions::Extension* second = AddSearchOverrideExtension("second");
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), second->id()));
  service()->OnInstalledExtensionsLoadedForTest();
  EXPECT_FALSE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), second->id()));
  EXPECT_TRUE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), first_enabled->id()));

  ExtensionSettingsOverriddenDialog second_controller(
      CreateTestDialogParams(second->id()), *profile());
  EXPECT_TRUE(second_controller.ShouldShow());
}

// Verifies the feature rollback edge case: disabling the feature clears the
// profile completion flag while leaving existing per-extension suppression
// flags intact, so re-enabling retains earlier exemptions and also covers
// extensions installed while the feature was off.
TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       SimpleOverrideSnapshotReRunsAfterRollback) {
  const extensions::Extension* pre_rollback =
      AddSearchOverrideExtension("pre_rollback");

  {
    base::test::ScopedFeatureList enabled;
    enabled.InitAndEnableFeature(kSearchEngineUnconditionalDialog);
    service()->OnInstalledExtensionsLoadedForTest();
    EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
        kMarkedExistingSearchOverrideExtensions));
    EXPECT_TRUE(simple_override_confirmation::IsSearchAckSuppressed(
        *profile(), pre_rollback->id()));
  }

  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(kSearchEngineUnconditionalDialog);
    service()->OnInstalledExtensionsLoadedForTest();
    EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
        kMarkedExistingSearchOverrideExtensions));
    EXPECT_TRUE(simple_override_confirmation::IsSearchAckSuppressed(
        *profile(), pre_rollback->id()));
  }

  const extensions::Extension* interim = AddSearchOverrideExtension("interim");

  base::test::ScopedFeatureList re_enabled;
  re_enabled.InitAndEnableFeature(kSearchEngineUnconditionalDialog);
  service()->OnInstalledExtensionsLoadedForTest();
  EXPECT_TRUE(profile()->GetPrefs()->GetBoolean(
      kMarkedExistingSearchOverrideExtensions));
  EXPECT_TRUE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), pre_rollback->id()));
  EXPECT_TRUE(simple_override_confirmation::IsSearchAckSuppressed(
      *profile(), interim->id()));

  ExtensionSettingsOverriddenDialog pre_rollback_controller(
      CreateTestDialogParams(pre_rollback->id()), *profile());
  EXPECT_FALSE(pre_rollback_controller.ShouldShow());

  ExtensionSettingsOverriddenDialog interim_controller(
      CreateTestDialogParams(interim->id()), *profile());
  EXPECT_FALSE(interim_controller.ShouldShow());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       RecordsSearchOverrideStackWhenShown) {
  base::HistogramTester histogram_tester;
  const extensions::Extension* extension = AddExtension();

  // A search dialog whose "previous choice" is an extension the user never
  // acknowledged.
  auto create_params = [&]() {
    ExtensionSettingsOverriddenDialog::Params params =
        CreateTestDialogParams(extension->id());
    params.search_override_stack.emplace();
    params.search_override_stack->state = extensions::SearchOverrideStackState::
        kUnacknowledgedChainOverNonExtensionDefault;
    params.search_override_stack->unacknowledged_chain_length = 2;
    return params;
  };

  {
    ExtensionSettingsOverriddenDialog controller(create_params(), *profile());
    EXPECT_TRUE(controller.ShouldShow());
    controller.OnDialogWillBeShown();
    controller.HandleDialogResult(DialogResult::kDialogDismissed);
  }

  histogram_tester.ExpectUniqueSample(
      kStackStateHistogramName,
      extensions::SearchOverrideStackState::
          kUnacknowledgedChainOverNonExtensionDefault,
      1);
  histogram_tester.ExpectUniqueSample(kChainLengthHistogramName, 2, 1);
  histogram_tester.ExpectUniqueSample(
      kDialogResultForChainOverDefaultHistogramName,
      DialogResult::kDialogDismissed, 1);
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       DoesNotRecordSearchOverrideStackWithoutOne) {
  base::HistogramTester histogram_tester;
  const extensions::Extension* extension = AddExtension();

  ExtensionSettingsOverriddenDialog controller(
      CreateTestDialogParams(extension->id()), *profile());
  EXPECT_TRUE(controller.ShouldShow());
  controller.OnDialogWillBeShown();
  controller.HandleDialogResult(DialogResult::kKeepNewSettings);

  histogram_tester.ExpectTotalCount(kStackStateHistogramName, 0);
  histogram_tester.ExpectTotalCount(kChainLengthHistogramName, 0);
  EXPECT_TRUE(histogram_tester
                  .GetTotalCountsForPrefix("Extensions.SettingsOverridden."
                                           "SearchOverriddenDialogResult.")
                  .empty());
}

TEST_F(ExtensionSettingsOverriddenDialogUnitTest,
       ExplicitChoiceDialogLimitsToOneActiveDialogAtATime) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      extensions_features::kSearchEngineExplicitChoiceDialog);

  const extensions::Extension* extension_one = AddExtension("one");
  const extensions::Extension* extension_two = AddExtension("two");

  auto create_explicit_choice_params = [](const extensions::ExtensionId& id) {
    ExtensionSettingsOverriddenDialog::Params params =
        CreateTestDialogParams(id);
    params.content.previous_setting.emplace();
    params.content.new_setting.emplace();
    return params;
  };

  ExtensionSettingsOverriddenDialog first_dialog(
      create_explicit_choice_params(extension_one->id()), *profile());
  EXPECT_TRUE(first_dialog.ShouldShow());
  first_dialog.OnDialogWillBeShown();

  // While an explicit-choice dialog is open, a second one is blocked, while
  // non-explicit-choice dialogs remain unaffected.
  ExtensionSettingsOverriddenDialog second_dialog(
      create_explicit_choice_params(extension_two->id()), *profile());
  EXPECT_FALSE(second_dialog.ShouldShow());
  ExtensionSettingsOverriddenDialog other_dialog(
      CreateTestDialogParams(extension_two->id()), *profile());
  EXPECT_TRUE(other_dialog.ShouldShow());

  // Closing the first dialog releases the lock before running the result
  // callback so a follow-up dialog can show immediately.
  bool callback_ran = false;
  first_dialog.SetDialogResultCallback(
      base::BindLambdaForTesting([&](DialogResult) {
        callback_ran = true;
        EXPECT_TRUE(second_dialog.ShouldShow());
      }));
  first_dialog.HandleDialogResult(DialogResult::kDialogDismissed);
  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(second_dialog.ShouldShow());
}
