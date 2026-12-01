// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/extensions/settings_api_bubble_helpers.h"

#include <memory>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "chrome/browser/extensions/extension_url_overrides_registrar.h"
#include "chrome/browser/profiles/profile.h"
#include "components/crx_file/id_util.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#include <cstddef>
#include <optional>

#include "base/check.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/extensions/extension_settings_overridden_dialog.h"
#include "chrome/test/base/search_test_utils.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/sync/model/string_ordinal.h"
#include "extensions/browser/extension_pref_store.h"
#include "extensions/browser/extension_pref_value_map_factory.h"
#include "extensions/browser/extension_prefs_helper.h"
#include "extensions/browser/extension_prefs_helper_factory.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/install_flag.h"
#include "extensions/browser/permissions/permissions_updater.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

namespace extensions {

namespace {

std::unique_ptr<KeyedService> BuildOverrideRegistrar(
    content::BrowserContext* context) {
  return std::make_unique<ExtensionUrlOverridesRegistrar>(context);
}

scoped_refptr<const Extension> GetNtpExtension(const std::string& name) {
  return ExtensionBuilder()
      .SetManifest(base::DictValue()
                       .Set("name", name)
                       .Set("version", "1.0")
                       .Set("manifest_version", 2)
                       .Set("chrome_url_overrides",
                            base::DictValue().Set("newtab", "newtab.html")))
      .SetID(crx_file::id_util::GenerateId(name))
      .Build();
}

}  // namespace

using SettingsApiBubbleHelpersUnitTest = ExtensionServiceTestBase;

TEST_F(SettingsApiBubbleHelpersUnitTest, TestAcknowledgeExistingExtensions) {
  base::AutoReset<bool> ack_existing =
      SetAcknowledgeExistingNtpExtensionsForTesting(true);

  InitializeEmptyExtensionService();
  ExtensionUrlOverridesRegistrar::GetFactoryInstance()->SetTestingFactory(
      profile(), base::BindRepeating(&BuildOverrideRegistrar));
  // We need to trigger the instantiation of the WebUIOverrideRegistrar for
  // it to be constructed, since by default it's not constructed in tests.
  ExtensionUrlOverridesRegistrar::GetFactoryInstance()->Get(profile());

  // Create an extension overriding the NTP.
  scoped_refptr<const Extension> first = GetNtpExtension("first");
  registrar()->AddExtension(first);

  auto is_acknowledged = [this](const ExtensionId& id) {
    bool is_acked = false;
    return ExtensionPrefs::Get(profile())->ReadPrefAsBoolean(
               id, kNtpOverridingExtensionAcknowledged, &is_acked) &&
           is_acked;
  };
  // By default, the extension should not be acknowledged.
  EXPECT_FALSE(is_acknowledged(first->id()));

  // Acknowledge existing extensions. Now, `first` should be acknowledged.
  AcknowledgePreExistingNtpExtensions(profile());
  EXPECT_TRUE(is_acknowledged(first->id()));

  // Install a second NTP-overriding extension. The new extension should not be
  // acknowledged.
  scoped_refptr<const Extension> second = GetNtpExtension("second");
  registrar()->AddExtension(second);
  EXPECT_FALSE(is_acknowledged(second->id()));

  // Try acknowledging existing extensions. Since we already did this once for
  // this profile, this should have no effect, and we should still consider the
  // second extension unacknowledged.
  AcknowledgePreExistingNtpExtensions(profile());
  EXPECT_FALSE(is_acknowledged(second->id()));

  // But the first should still be acknowledged.
  EXPECT_TRUE(is_acknowledged(first->id()));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
class SearchDialogCreationUnitTest : public ExtensionServiceTestBase,
                                     public testing::WithParamInterface<bool> {
 public:
  SearchDialogCreationUnitTest() {
    feature_list_.InitWithFeatureState(
        extensions_features::kSearchEngineExplicitChoiceDialog, GetParam());
  }

  void SetUp() override {
    ExtensionServiceTestBase::SetUp();

    ExtensionServiceInitParams params;
    params.prefs_content = "";
    params.testing_factories.emplace_back(
        ExtensionPrefsHelperFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<ExtensionPrefsHelper>(
              ExtensionPrefs::Get(context),
              ExtensionPrefValueMapFactory::GetForBrowserContext(context));
        }));
    params.testing_factories.emplace_back(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));

    InitializeExtensionService(std::move(params));

    profile()->GetPrefs()->UpdateExtensionPrefStore(
        base::MakeRefCounted<ExtensionPrefStore>(
            ExtensionPrefValueMapFactory::GetForBrowserContext(profile()),
            /*incognito_pref_store=*/false));

    search_test_utils::WaitForTemplateURLServiceToLoad(GetTemplateURLService());
    GetTemplateURLService()->RepairPrepopulatedSearchEngines();
  }

  TemplateURLService* GetTemplateURLService() {
    return TemplateURLServiceFactory::GetForProfile(profile());
  }

  const Extension* AddSearchOverrideExtension(
      const std::string& name = "Test Extension",
      const std::string& keyword = "ext",
      const std::string& search_url =
          "https://www.example.com/?q={searchTerms}",
      std::optional<std::string> post_params = std::nullopt) {
    base::DictValue search_provider;
    search_provider.Set("name", name);
    search_provider.Set("keyword", keyword);
    search_provider.Set("search_url", search_url);
    search_provider.Set("favicon_url", "https://www.example.com/favicon.ico");
    search_provider.Set("encoding", "UTF-8");
    search_provider.Set("is_default", true);
    if (post_params) {
      search_provider.Set("search_url_post_params", *post_params);
    }

    ExtensionBuilder builder(name);
    builder
        .SetID(crx_file::id_util::GenerateId(base::StrCat(
            {name, "_", base::NumberToString(next_extension_id_++)})))
        .SetManifestKey("chrome_settings_overrides",
                        base::DictValue().Set("search_provider",
                                              std::move(search_provider)))
        .AddAPIPermission("storage");

    scoped_refptr<const Extension> extension = builder.Build();
    const ExtensionId id = extension->id();
    PermissionsUpdater(profile()).GrantActivePermissions(extension.get());
    registrar()->OnExtensionInstalled(
        extension.get(), syncer::StringOrdinal::CreateInitialOrdinal(),
        kInstallFlagInstallImmediately);
    const Extension* enabled = registry()->enabled_extensions().GetByID(id);
    CHECK(enabled);
    return enabled;
  }

  AutocompleteMatch MakeSearchMatch(
      omnibox::AutocompleteMatchType type =
          omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
      std::optional<std::u16string> keyword = std::nullopt) {
    AutocompleteMatch match(nullptr, 500, false, type);
    const TemplateURL* dse =
        GetTemplateURLService()->GetDefaultSearchProvider();
    CHECK(dse);
    match.keyword = keyword.value_or(dse->keyword());
    match.destination_url =
        dse->GenerateSearchURL(GetTemplateURLService()->search_terms_data());
    return match;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  size_t next_extension_id_ = 0;
};

TEST_P(SearchDialogCreationUnitTest, CreatesDialogForDseSearchMatch) {
  AddSearchOverrideExtension();

  EXPECT_TRUE(CreateExtensionControlledSearchDialogIfNeeded(*profile(),
                                                            MakeSearchMatch()));
}

TEST_P(SearchDialogCreationUnitTest,
       DoesNotCreateDialogWhenMatchIsNotDseSearch) {
  AddSearchOverrideExtension();

  // Non-search navigation.
  EXPECT_FALSE(CreateExtensionControlledSearchDialogIfNeeded(
      *profile(),
      MakeSearchMatch(omnibox::AutocompleteMatchType::kUrlWhatYouTyped)));

  // Explicit keyword-mode search on another engine.
  EXPECT_FALSE(CreateExtensionControlledSearchDialogIfNeeded(
      *profile(),
      MakeSearchMatch(omnibox::AutocompleteMatchType::kSearchOtherEngine)));

  // Search match whose keyword does not match the active DSE is filtered out
  // only when the explicit-choice feature is enabled to avoid changing legacy
  // behavior.
  EXPECT_EQ(!GetParam(),
            static_cast<bool>(CreateExtensionControlledSearchDialogIfNeeded(
                *profile(),
                MakeSearchMatch(omnibox::AutocompleteMatchType::kSearchSuggest,
                                u"other_keyword"))));
}

TEST_P(SearchDialogCreationUnitTest,
       DoesNotCreateDialogWhenMatchKeywordIsEmptyUnderExplicitChoice) {
  AddSearchOverrideExtension();

  EXPECT_EQ(
      !GetParam(),
      static_cast<bool>(CreateExtensionControlledSearchDialogIfNeeded(
          *profile(),
          MakeSearchMatch(omnibox::AutocompleteMatchType::kSearchWhatYouTyped,
                          u""))));
}

TEST_P(SearchDialogCreationUnitTest, CreatesDialogForPostSearchProvider) {
  AddSearchOverrideExtension("Post Search", "post",
                             "https://www.example.com/search",
                             "q={searchTerms}");

  EXPECT_TRUE(CreateExtensionControlledSearchDialogIfNeeded(*profile(),
                                                            MakeSearchMatch()));
}

TEST_P(SearchDialogCreationUnitTest,
       CreatesDialogForDuplicateQueryKeysAndPathParams) {
  AddSearchOverrideExtension(
      "Complex Template Search", "complex",
      "https://www.example.com/search/{searchTerms}?a=1&a=2");

  EXPECT_TRUE(CreateExtensionControlledSearchDialogIfNeeded(*profile(),
                                                            MakeSearchMatch()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         SearchDialogCreationUnitTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "ExplicitChoice" : "KeepOrBack";
                         });
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

}  // namespace extensions
