// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/people_section.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/commerce/shopping_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/commerce/core/mock_shopping_service.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/features.h"
#include "components/sync/test/test_sync_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_shortcut_manager.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "base/values.h"
#include "components/metrics/metrics_features.h"
#include "components/spellcheck/browser/pref_names.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "components/user_manager/user_manager.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::UnorderedElementsAreArray;

class SettingsSearchPeopleSectionTest : public testing::Test {
 public:
  void ResetSection() { section_.reset(); }

 protected:
  void RegisterItems() { RegisterItems(&profile_); }

  void RegisterItems(Profile* profile) {
    section_.reset();
    registry_.emplace();
    section_ = std::make_unique<PeopleSection>(&*registry_, profile);
  }

  std::vector<SettingId> GetIds() const {
    std::vector<SettingId> ids;
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      ids.push_back(item->id());
    }
    return ids;
  }

  const SettingsSearchItem& GetItem(SettingId id) const {
    for (const raw_ptr<SettingsSearchItem>& item : registry_->GetItems()) {
      if (item->id() == id) {
        return *item;
      }
    }
    NOTREACHED();
  }

  TestingProfile& CreateProfileWithIdentityAndSync(
      syncer::TestSyncService** out_sync_service = nullptr) {
    section_.reset();
    TestingProfile::Builder builder;
    builder.AddTestingFactories(IdentityTestEnvironmentProfileAdaptor::
                                    GetIdentityTestEnvironmentFactories());
    builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));
    custom_profile_ = builder.Build();
    if (out_sync_service) {
      *out_sync_service = static_cast<syncer::TestSyncService*>(
          SyncServiceFactory::GetForProfile(custom_profile_.get()));
    }
    return *custom_profile_;
  }

  TestingProfile& profile() { return profile_; }

#if BUILDFLAG(IS_CHROMEOS)
  ash::FakeChromeUserManager* user_manager() {
    return static_cast<ash::FakeChromeUserManager*>(
        user_manager::UserManager::Get());
  }
#endif

 private:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  // Declared before `section_` so `section_` detaches observers before
  // `custom_profile_` is destroyed.
  std::unique_ptr<TestingProfile> custom_profile_;
  std::optional<SettingsSearchRegistry> registry_{std::in_place};
  std::unique_ptr<PeopleSection> section_;
};

TEST_F(SettingsSearchPeopleSectionTest, RegistersStaticPeopleItems) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      metrics::features::kRestructureMetricsConsentSettings);
#endif
  RegisterItems();

  // Keep in sync with `PeopleSection::RegisterSearchItems()`, in the order the
  // items are registered there.
  std::vector<SettingId> expected = {
      SettingId::kHome,
      SettingId::kGoogleServices,
#if !BUILDFLAG(IS_CHROMEOS)
      SettingId::kCustomizeProfile,
      SettingId::kImportData,
      SettingId::kProfileName,
      SettingId::kProfileThemeColor,
      SettingId::kProfileAvatar,
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      SettingId::kAllowChromeSignin,
#endif
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#if BUILDFLAG(IS_CHROMEOS)
      SettingId::kOpenChromeOsMetricsReporting,
#else
      SettingId::kMetricsReporting,
#endif
#endif
      SettingId::kMakeSearchesAndBrowsingBetter,
      SettingId::kImproveSearchSuggestions,
  };
  EXPECT_THAT(GetIds(), UnorderedElementsAreArray(expected));
}

TEST_F(SettingsSearchPeopleSectionTest, PageItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& page = GetItem(SettingId::kHome);
  EXPECT_EQ("/", page.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME), page.GetTitle());
  EXPECT_THAT(page.breadcrumbs(), IsEmpty());
  EXPECT_THAT(page.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_HOME)));
}

TEST_F(SettingsSearchPeopleSectionTest, EntryRowsRouteToWhatTheyOpen) {
  RegisterItems();

  const SettingsSearchItem& google_services =
      GetItem(SettingId::kGoogleServices);
  EXPECT_EQ("/googleServices", google_services.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_GOOGLE_SERVICES_PAGE_TITLE),
            google_services.GetTitle());
  EXPECT_THAT(google_services.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME)));
  EXPECT_THAT(google_services.GetSynonyms(), IsEmpty());

#if !BUILDFLAG(IS_CHROMEOS)
  const SettingsSearchItem& customize_profile =
      GetItem(SettingId::kCustomizeProfile);
  EXPECT_EQ("/manageProfile", customize_profile.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_CUSTOMIZE_PROFILE),
            customize_profile.GetTitle());
  EXPECT_THAT(customize_profile.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME)));
  EXPECT_THAT(
      customize_profile.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_CUSTOMIZE_PROFILE)));

  const SettingsSearchItem& import_data = GetItem(SettingId::kImportData);
  EXPECT_EQ("/importData", import_data.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_IMPORT_SETTINGS_TITLE),
            import_data.GetTitle());
  EXPECT_THAT(import_data.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME)));
  EXPECT_THAT(import_data.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_IMPORT_DATA)));
#endif
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(SettingsSearchPeopleSectionTest, ManageProfileSubpageItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& name = GetItem(SettingId::kProfileName);
  EXPECT_EQ("/manageProfile", name.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTING_NAME_YOUR_PROFILE),
            name.GetTitle());
  EXPECT_THAT(
      name.breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_CUSTOMIZE_PROFILE)));
  EXPECT_THAT(name.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& color = GetItem(SettingId::kProfileThemeColor);
  EXPECT_EQ("/manageProfile", color.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_PICK_A_THEME_COLOR),
            color.GetTitle());
  EXPECT_EQ(name.breadcrumbs(), color.breadcrumbs());

  const SettingsSearchItem& avatar = GetItem(SettingId::kProfileAvatar);
  EXPECT_EQ("/manageProfile", avatar.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_PICK_AN_AVATAR),
            avatar.GetTitle());
  EXPECT_EQ(name.breadcrumbs(), avatar.breadcrumbs());
}
#endif

TEST_F(SettingsSearchPeopleSectionTest, GoogleServicesSubpageItemMetadata) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      metrics::features::kRestructureMetricsConsentSettings);
#endif
  RegisterItems();

  const SettingsSearchItem& url_collection =
      GetItem(SettingId::kMakeSearchesAndBrowsingBetter);
  EXPECT_EQ("/googleServices", url_collection.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_ENABLE_URL_KEYED_ANONYMIZED_DATA_COLLECTION),
            url_collection.GetTitle());
  EXPECT_THAT(url_collection.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                          l10n_util::GetStringUTF16(
                              IDS_SETTINGS_GOOGLE_SERVICES_PAGE_TITLE)));
  EXPECT_THAT(url_collection.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& suggest =
      GetItem(SettingId::kImproveSearchSuggestions);
  EXPECT_EQ("/googleServices", suggest.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SUGGEST_PREF),
            suggest.GetTitle());
  EXPECT_EQ(url_collection.breadcrumbs(), suggest.breadcrumbs());
  EXPECT_THAT(suggest.GetSynonyms(), IsEmpty());

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#if BUILDFLAG(IS_CHROMEOS)
  const SettingsSearchItem& metrics =
      GetItem(SettingId::kOpenChromeOsMetricsReporting);
#else
  const SettingsSearchItem& metrics = GetItem(SettingId::kMetricsReporting);
#endif
  EXPECT_EQ("/googleServices", metrics.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_ENABLE_LOGGING_PREF),
            metrics.GetTitle());
  EXPECT_EQ(url_collection.breadcrumbs(), metrics.breadcrumbs());
  EXPECT_THAT(metrics.GetSynonyms(), IsEmpty());
#endif
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(SettingsSearchPeopleSectionTest, SigninAvailableGating) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  base::ScopedClosureRunner reset_section(base::BindOnce(
      &SettingsSearchPeopleSectionTest::ResetSection, base::Unretained(this)));
  ASSERT_TRUE(profile_manager.SetUp());
  TestingProfile* managed_profile = profile_manager.CreateTestingProfile("p1");

  RegisterItems(managed_profile);
  EXPECT_THAT(GetIds(), Contains(SettingId::kAllowChromeSignin));
  const SettingsSearchItem& signin = GetItem(SettingId::kAllowChromeSignin);
  EXPECT_EQ("/googleServices", signin.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SIGNIN_ALLOWED),
            signin.GetTitle());
  EXPECT_THAT(signin.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                          l10n_util::GetStringUTF16(
                              IDS_SETTINGS_GOOGLE_SERVICES_PAGE_TITLE)));
  EXPECT_THAT(signin.GetSynonyms(), IsEmpty());

  ProfileAttributesEntry* entry =
      profile_manager.profile_attributes_storage()
          ->GetProfileAttributesWithPath(managed_profile->GetPath());
  ASSERT_NE(nullptr, entry);
  entry->SetProfileManagementEnrollmentToken("enrollment-token");

  RegisterItems(managed_profile);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAllowChromeSignin)));
}
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST_F(SettingsSearchPeopleSectionTest,
       MetricsReportingHiddenUnderConsentRestructure) {
  base::test::ScopedFeatureList feature_list{
      metrics::features::kRestructureMetricsConsentSettings};
  RegisterItems();

#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_THAT(GetIds(),
              Not(Contains(SettingId::kOpenChromeOsMetricsReporting)));
#else
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kMetricsReporting)));
#endif
}
#endif

TEST_F(SettingsSearchPeopleSectionTest, SearchAggregatorSuggest) {
  TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      &profile(),
      base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(&profile());
  ASSERT_NE(nullptr, service);

  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSearchAggregatorSuggest)));

  TemplateURLData data;
  data.SetShortName(u"Org");
  data.SetKeyword(u"org");
  data.SetURL("https://org.example/search?q={searchTerms}");
  data.policy_origin = TemplateURLData::PolicyOrigin::kSearchAggregator;
  service->Add(std::make_unique<TemplateURL>(data));

  RegisterItems();
  EXPECT_THAT(GetIds(), Contains(SettingId::kSearchAggregatorSuggest));
  const SettingsSearchItem& item = GetItem(SettingId::kSearchAggregatorSuggest);
  EXPECT_EQ("/googleServices", item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SEARCH_AGGREGATOR_PREF),
            item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                          l10n_util::GetStringUTF16(
                              IDS_SETTINGS_GOOGLE_SERVICES_PAGE_TITLE)));
  EXPECT_THAT(item.GetSynonyms(), IsEmpty());
}

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST_F(SettingsSearchPeopleSectionTest,
       EnhancedSpellCheckFollowsDictionariesPref) {
#if BUILDFLAG(IS_CHROMEOS)
  constexpr SettingId kSpellCheckId =
      SettingId::kOpenChromeOsEnhancedSpellCheck;
#else
  constexpr SettingId kSpellCheckId = SettingId::kEnhancedSpellCheck;
#endif
  profile().GetPrefs()->SetList(spellcheck::prefs::kSpellCheckDictionaries,
                                base::ListValue());
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(kSpellCheckId)));

  // Adding a dictionary registers the item without reconstructing the section.
  profile().GetPrefs()->SetList(spellcheck::prefs::kSpellCheckDictionaries,
                                base::ListValue().Append("en-US"));
  EXPECT_THAT(GetIds(), Contains(kSpellCheckId));
  const SettingsSearchItem& item = GetItem(kSpellCheckId);
  EXPECT_EQ("/googleServices", item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_SPELLING_PREF),
            item.GetTitle());
  EXPECT_THAT(item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                          l10n_util::GetStringUTF16(
                              IDS_SETTINGS_GOOGLE_SERVICES_PAGE_TITLE)));
  EXPECT_THAT(item.GetSynonyms(), IsEmpty());

  // Clearing dictionaries removes it again.
  profile().GetPrefs()->SetList(spellcheck::prefs::kSpellCheckDictionaries,
                                base::ListValue());
  EXPECT_THAT(GetIds(), Not(Contains(kSpellCheckId)));
}
#endif

#if !BUILDFLAG(IS_CHROMEOS)
class FakeProfileShortcutManager : public ProfileShortcutManager {
 public:
  explicit FakeProfileShortcutManager(bool can_create)
      : can_create_(can_create) {}
  ~FakeProfileShortcutManager() override = default;

  void CreateOrUpdateProfileIcon(const base::FilePath& profile_path) override {}
  void CreateProfileShortcut(const base::FilePath& profile_path) override {}
  void RemoveProfileShortcuts(const base::FilePath& profile_path) override {}
  void HasProfileShortcuts(const base::FilePath& profile_path,
                           base::OnceCallback<void(bool)> callback) override {}
  void GetShortcutProperties(const base::FilePath& profile_path,
                             base::CommandLine* command_line,
                             std::wstring* name,
                             base::FilePath* icon_path) override {}
  bool CanCreateProfileShortcut(const base::FilePath& profile_path) override {
    return can_create_;
  }

 private:
  bool can_create_;
};

TEST_F(SettingsSearchPeopleSectionTest,
       CreateProfileShortcutFollowsProfileCount) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  // Destroy `section_` before `profile_manager` tears down its
  // `ProfileAttributesStorage`, even if an assertion fails early.
  base::ScopedClosureRunner reset_section(base::BindOnce(
      &SettingsSearchPeopleSectionTest::ResetSection, base::Unretained(this)));
  ASSERT_TRUE(profile_manager.SetUp());
  profile_manager.profile_manager()->SetProfileShortcutManagerForTesting(
      std::make_unique<FakeProfileShortcutManager>(/*can_create=*/true));

  TestingProfile* profile = profile_manager.CreateTestingProfile("p1");
  RegisterItems(profile);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kCreateProfileShortcut)));

  // Adding a second profile registers the item without reconstructing.
  profile_manager.CreateTestingProfile("p2");
  EXPECT_THAT(GetIds(), Contains(SettingId::kCreateProfileShortcut));
  const SettingsSearchItem& item = GetItem(SettingId::kCreateProfileShortcut);
  EXPECT_EQ("/manageProfile", item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_CREATE_SHORTCUT),
            item.GetTitle());
  EXPECT_THAT(
      item.breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                  l10n_util::GetStringUTF16(IDS_SETTINGS_CUSTOMIZE_PROFILE)));
  EXPECT_THAT(item.GetSynonyms(), IsEmpty());

  // Removing the second profile removes it again.
  profile_manager.DeleteTestingProfile("p2");
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kCreateProfileShortcut)));
}
#endif

TEST_F(SettingsSearchPeopleSectionTest,
       SignedInRegistersAccountItemsDynamically) {
  base::test::ScopedFeatureList feature_list(
      syncer::kDeviceTabVisibilitySettings);
  TestingProfile& auth_profile = CreateProfileWithIdentityAndSync();
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(&auth_profile);
  RegisterItems(&auth_profile);

#if !BUILDFLAG(IS_CHROMEOS)
  // Signed out with SyncService present shows "Sign in to Chrome", and follows
  // prefs::kSigninAllowed dynamically.
  EXPECT_THAT(GetIds(), Contains(SettingId::kSignIn));
  EXPECT_EQ("/", GetItem(SettingId::kSignIn).route_path());
  auth_profile.GetPrefs()->SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSignIn)));
  auth_profile.GetPrefs()->SetBoolean(prefs::kSigninAllowed, true);
  EXPECT_THAT(GetIds(), Contains(SettingId::kSignIn));
#endif
  EXPECT_THAT(GetIds(), Contains(SettingId::kGoogleServices));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAccount)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSyncAndGoogleServices)));
  EXPECT_EQ("/googleServices",
            GetItem(SettingId::kMakeSearchesAndBrowsingBetter).route_path());

  // Signing in dynamically adds Account items without reconstructing.
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);

  EXPECT_THAT(GetIds(), Contains(SettingId::kAccount));
  const SettingsSearchItem& account_item = GetItem(SettingId::kAccount);
  EXPECT_EQ("/account", account_item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_ACCOUNT_PAGE_TITLE),
            account_item.GetTitle());
  EXPECT_THAT(account_item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME)));
  EXPECT_THAT(account_item.GetSynonyms(), Not(IsEmpty()));

  EXPECT_THAT(GetIds(), Contains(SettingId::kManageGoogleAccount));
  EXPECT_EQ("/account", GetItem(SettingId::kManageGoogleAccount).route_path());
  EXPECT_THAT(GetIds(), Contains(SettingId::kDeviceTabVisibility));
  EXPECT_EQ("/deviceTabVisibility",
            GetItem(SettingId::kDeviceTabVisibility).route_path());
  EXPECT_THAT(GetIds(), Contains(SettingId::kGoogleServices));
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_THAT(GetIds(), Contains(SettingId::kManageDeviceAccounts));
  EXPECT_EQ("/account", GetItem(SettingId::kManageDeviceAccounts).route_path());
#else
  EXPECT_THAT(GetIds(), Contains(SettingId::kSignOut));
  EXPECT_EQ("/account", GetItem(SettingId::kSignOut).route_path());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSignIn)));
#endif
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  EXPECT_THAT(GetIds(), Contains(SettingId::kChromeSigninUserChoice));
  EXPECT_EQ("/googleServices",
            GetItem(SettingId::kChromeSigninUserChoice).route_path());
#endif
}

TEST_F(SettingsSearchPeopleSectionTest,
       SyncingHidesGoogleServicesAndReroutesControls) {
  syncer::TestSyncService* sync_service = nullptr;
  TestingProfile& auth_profile =
      CreateProfileWithIdentityAndSync(&sync_service);
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(&auth_profile);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  auth_profile.GetPrefs()->SetList(spellcheck::prefs::kSpellCheckDictionaries,
                                   base::ListValue().Append("en-US"));
#endif
  RegisterItems(&auth_profile);
  EXPECT_EQ("/googleServices",
            GetItem(SettingId::kMakeSearchesAndBrowsingBetter).route_path());

  // Turning on Sync dynamically hides kGoogleServices and moves Google services
  // controls to /syncSetup.
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSync);
  sync_service->SetSignedIn(signin::ConsentLevel::kSync);
  sync_service->FireStateChanged();

  EXPECT_THAT(GetIds(), Contains(SettingId::kSyncAndGoogleServices));
  EXPECT_EQ("/syncSetup",
            GetItem(SettingId::kSyncAndGoogleServices).route_path());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGoogleServices)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAccount)));

  const SettingsSearchItem& search_better =
      GetItem(SettingId::kMakeSearchesAndBrowsingBetter);
  EXPECT_EQ("/syncSetup", search_better.route_path());
  EXPECT_THAT(
      search_better.breadcrumbs(),
      ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                  l10n_util::GetStringUTF16(
                      IDS_SETTINGS_SYNC_SYNC_AND_NON_PERSONALIZED_SERVICES)));
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#if BUILDFLAG(IS_CHROMEOS)
  constexpr SettingId kSpellCheckId =
      SettingId::kOpenChromeOsEnhancedSpellCheck;
#else
  constexpr SettingId kSpellCheckId = SettingId::kEnhancedSpellCheck;
#endif
  EXPECT_EQ("/syncSetup", GetItem(kSpellCheckId).route_path());
#endif
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_THAT(GetIds(), Contains(SettingId::kManageGoogleAccount));
  EXPECT_EQ("/", GetItem(SettingId::kManageGoogleAccount).route_path());
#endif
}

TEST_F(SettingsSearchPeopleSectionTest,
       PriceTrackingNotificationsRequiresSignedInAndEligible) {
  TestingProfile& auth_profile = CreateProfileWithIdentityAndSync();
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(&auth_profile);
  auto* shopping_service = static_cast<commerce::MockShoppingService*>(
      commerce::ShoppingServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &auth_profile,
          base::BindRepeating(
              [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                return std::make_unique<commerce::MockShoppingService>();
              })));
  shopping_service->SetIsShoppingListEligible(true);

  RegisterItems(&auth_profile);
  // Signed out: hidden even when eligible.
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kPriceTrackingNotifications)));

  // Signed in: shown on /googleServices.
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  EXPECT_THAT(GetIds(), Contains(SettingId::kPriceTrackingNotifications));
  EXPECT_EQ("/googleServices",
            GetItem(SettingId::kPriceTrackingNotifications).route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_PRICE_TRACKING_SETTINGS_TITLE),
            GetItem(SettingId::kPriceTrackingNotifications).GetTitle());
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(SettingsSearchPeopleSectionTest,
       SignOutUpdatesOnAccountManagementAcceptanceChanged) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  base::ScopedClosureRunner reset_section(base::BindOnce(
      &SettingsSearchPeopleSectionTest::ResetSection, base::Unretained(this)));
  ASSERT_TRUE(profile_manager.SetUp());
  TestingProfile* managed_profile = profile_manager.CreateTestingProfile(
      "p1", IdentityTestEnvironmentProfileAdaptor::
                GetIdentityTestEnvironmentFactories());
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(managed_profile);
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);

  RegisterItems(managed_profile);
  EXPECT_THAT(GetIds(), Contains(SettingId::kSignOut));

  // Even without a ProfileShortcutManager, accepting account management
  // notifies PeopleSection via ProfileAttributesStorage and hides kSignOut.
  ProfileAttributesEntry* entry =
      profile_manager.profile_attributes_storage()
          ->GetProfileAttributesWithPath(managed_profile->GetPath());
  ASSERT_NE(nullptr, entry);
  entry->SetUserAcceptedAccountManagement(true);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSignOut)));

  entry->SetUserAcceptedAccountManagement(false);
  EXPECT_THAT(GetIds(), Contains(SettingId::kSignOut));
}
#endif

TEST_F(SettingsSearchPeopleSectionTest, SignedInRegistersAccountSyncControls) {
  syncer::TestSyncService* sync_service = nullptr;
  TestingProfile& auth_profile =
      CreateProfileWithIdentityAndSync(&sync_service);
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(&auth_profile);
  RegisterItems(&auth_profile);

  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  sync_service->FireStateChanged();

  // Account sync controls and shared rows live on /account.
  for (SettingId id : {
           SettingId::kSyncHistoryAndTabs,
           SettingId::kSyncBookmarks,
           SettingId::kSyncReadingList,
           SettingId::kSyncAddressesAndMore,
           SettingId::kSyncPaymentMethods,
           SettingId::kSyncPasswordsAndPasskeys,
           SettingId::kSyncSettings,
           SettingId::kSyncApps,
           SettingId::kSyncExtensions,
           SettingId::kSyncThemes,
           SettingId::kSyncProductComparisons,
           SettingId::kManageSyncedData,
           SettingId::kPersonalizeGoogleServices,
           SettingId::kEncryptionOptions,
       }) {
    EXPECT_THAT(GetIds(), Contains(id));
    EXPECT_EQ("/account", GetItem(id).route_path());
    EXPECT_THAT(GetItem(id).breadcrumbs(),
                ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                            l10n_util::GetStringUTF16(
                                IDS_SETTINGS_ACCOUNT_PAGE_TITLE)));
  }

  // Legacy-sync-only items are absent while only signed in.
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kManageWhatYouSync)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSyncHistory)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSyncOpenTabs)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSyncSavedTabGroups)));

  // Child profiles hide "Chrome data in your account".
  auth_profile.SetIsSupervisedProfile();
  sync_service->FireStateChanged();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kManageSyncedData)));
}

TEST_F(SettingsSearchPeopleSectionTest,
       SyncingRegistersSyncControlsAndDataTypes) {
  syncer::TestSyncService* sync_service = nullptr;
  TestingProfile& auth_profile =
      CreateProfileWithIdentityAndSync(&sync_service);
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(&auth_profile);
  RegisterItems(&auth_profile);

  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSync);
  sync_service->SetSignedIn(signin::ConsentLevel::kSync);
  sync_service->FireStateChanged();

  EXPECT_THAT(GetIds(), Contains(SettingId::kManageWhatYouSync));
  EXPECT_EQ("/syncSetup/advanced",
            GetItem(SettingId::kManageWhatYouSync).route_path());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSyncHistoryAndTabs)));

  for (SettingId id : {
           SettingId::kSyncBookmarks,
           SettingId::kSyncReadingList,
           SettingId::kSyncAddressesAndMore,
           SettingId::kSyncPaymentMethods,
           SettingId::kSyncPasswordsAndPasskeys,
           SettingId::kSyncSettings,
           SettingId::kSyncApps,
           SettingId::kSyncExtensions,
           SettingId::kSyncThemes,
           SettingId::kSyncProductComparisons,
           SettingId::kSyncHistory,
           SettingId::kSyncOpenTabs,
           SettingId::kSyncSavedTabGroups,
       }) {
    EXPECT_THAT(GetIds(), Contains(id));
    EXPECT_EQ("/syncSetup/advanced", GetItem(id).route_path());
    EXPECT_THAT(
        GetItem(id).breadcrumbs(),
        ElementsAre(l10n_util::GetStringUTF16(IDS_SETTINGS_HOME),
                    l10n_util::GetStringUTF16(
                        IDS_SETTINGS_SYNC_SYNC_AND_NON_PERSONALIZED_SERVICES),
                    l10n_util::GetStringUTF16(
                        IDS_SETTINGS_NEW_SYNC_ADVANCED_PAGE_TITLE)));
  }

  for (SettingId id : {
           SettingId::kManageSyncedData,
           SettingId::kPersonalizeGoogleServices,
           SettingId::kEncryptionOptions,
       }) {
    EXPECT_THAT(GetIds(), Contains(id));
    EXPECT_EQ("/syncSetup", GetItem(id).route_path());
  }

  // Passphrase required hides Encryption options dynamically.
  sync_service->GetUserSettings()->SetPassphraseRequired();
  sync_service->FireStateChanged();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kEncryptionOptions)));

  // Disabling sync by enterprise policy hides the sync section controls.
  sync_service->SetAllowedByEnterprisePolicy(false);
  sync_service->FireStateChanged();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kManageWhatYouSync)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kSyncBookmarks)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kManageSyncedData)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kPersonalizeGoogleServices)));
}

TEST_F(SettingsSearchPeopleSectionTest, GuestRegistersNothing) {
#if BUILDFLAG(IS_CHROMEOS)
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
#else
  profile().SetGuestSession(true);
#endif
  RegisterItems();

  EXPECT_THAT(GetIds(), IsEmpty());
}

}  // namespace

}  // namespace settings_search
