// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autocomplete/keyword_extensions_delegate_impl.h"

#include <memory>
#include <tuple>
#include <utility>
#include <vector>

#include "base/memory/ref_counted.h"
#include "base/path_service.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/extensions/test_extension_system.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/testing_profile.h"
#include "components/omnibox/browser/keyword_provider.h"
#include "components/omnibox/browser/mock_autocomplete_provider_client.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/search_engines_test_environment.h"
#include "components/search_engines/template_url_service.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/browser/unpacked_installer.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

class KeywordExtensionsDelegateImplTest : public ExtensionServiceTestBase {
 public:
  KeywordExtensionsDelegateImplTest() = default;

  KeywordExtensionsDelegateImplTest(const KeywordExtensionsDelegateImplTest&) =
      delete;
  KeywordExtensionsDelegateImplTest& operator=(
      const KeywordExtensionsDelegateImplTest&) = delete;

  ~KeywordExtensionsDelegateImplTest() override = default;

 protected:
  void SetUp() override;

  void RunTest(bool incognito);
};

void KeywordExtensionsDelegateImplTest::SetUp() {
  ExtensionServiceTestBase::SetUp();
  InitializeExtensionService(ExtensionServiceInitParams());
}

void KeywordExtensionsDelegateImplTest::RunTest(bool incognito) {
  search_engines::SearchEnginesTestEnvironment test_environment;
  MockAutocompleteProviderClient client;
  client.set_template_url_service(test_environment.template_url_service());
  scoped_refptr<KeywordProvider> keyword_provider =
      new KeywordProvider(&client, nullptr);

  // Load an extension.
  {
    base::FilePath path;
    ASSERT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &path));
    path = path.AppendASCII("extensions").AppendASCII("simple_with_popup");

    TestExtensionRegistryObserver load_observer(registry());
    scoped_refptr<UnpackedInstaller> installer(
        UnpackedInstaller::Create(profile()));
    installer->Load(path);
    EXPECT_TRUE(load_observer.WaitForExtensionInstalled());
  }

  ASSERT_EQ(1U, registry()->enabled_extensions().size());
  scoped_refptr<const Extension> extension =
      *(registry()->enabled_extensions().begin());
  ASSERT_FALSE(util::IsIncognitoEnabled(extension->id(), profile()));

  Profile* profile_to_use =
      incognito ? profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true)
                : profile();
  KeywordExtensionsDelegateImpl delegate_impl(profile_to_use,
                                              keyword_provider.get());
  KeywordExtensionsDelegate* delegate = &delegate_impl;
  EXPECT_NE(incognito, delegate->IsEnabledExtension(extension->id()));

  // Enable the extension in incognito mode, which requires a reload.
  {
    TestExtensionRegistryObserver observer(registry());
    util::SetIsIncognitoEnabled(extension->id(), profile(), true);
    EXPECT_TRUE(observer.WaitForExtensionInstalled());
  }

  ASSERT_EQ(1U, registry()->enabled_extensions().size());
  extension = *(registry()->enabled_extensions().begin());
  ASSERT_TRUE(util::IsIncognitoEnabled(extension->id(), profile()));
  EXPECT_TRUE(delegate->IsEnabledExtension(extension->id()));
}

TEST_F(KeywordExtensionsDelegateImplTest, IsEnabledExtension) {
  RunTest(false);
}

TEST_F(KeywordExtensionsDelegateImplTest, IsEnabledExtensionIncognito) {
  RunTest(true);
}

struct ScopedAgentOmniboxFeatures {
  explicit ScopedAgentOmniboxFeatures(std::tuple<bool, bool> params) {
    const auto [agents_enabled, featured_agent_search_enabled] = params;
    std::vector<base::test::FeatureRef> enabled = {
        extensions_features::kApiAgent};
    std::vector<base::test::FeatureRef> disabled;
    (agents_enabled ? enabled : disabled).push_back(features::kAgents);
    (featured_agent_search_enabled ? enabled : disabled)
        .push_back(omnibox::kFeaturedAgentExtensionSearch);
    feature_list.InitWithFeatures(enabled, disabled);
  }

  base::test::ScopedFeatureList feature_list;
};

class KeywordExtensionsDelegateImplAgentTest
    : private ScopedAgentOmniboxFeatures,
      public KeywordExtensionsDelegateImplTest,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  KeywordExtensionsDelegateImplAgentTest()
      : ScopedAgentOmniboxFeatures(GetParam()) {}
};

TEST_P(KeywordExtensionsDelegateImplAgentTest,
       IsEnabledExtensionIncognito_AgentExtension) {
  // `kFeaturedAgentExtensionSearch` is toggled by `ScopedAgentOmniboxFeatures`
  // and must not affect the non-regular-profile block.
  const bool expect_agent_blocked = std::get<0>(GetParam());

  search_engines::SearchEnginesTestEnvironment test_environment;
  MockAutocompleteProviderClient client;
  client.set_template_url_service(test_environment.template_url_service());
  auto keyword_provider =
      base::MakeRefCounted<KeywordProvider>(&client, nullptr);

  scoped_refptr<const Extension> agent_extension =
      ExtensionBuilder("Agent Extension")
          .SetManifestKey("agent", base::DictValue())
          .Build();
  registrar()->AddExtension(agent_extension);
  ExtensionPrefs::Get(profile())->SetIsIncognitoEnabled(agent_extension->id(),
                                                        true);
  ASSERT_TRUE(util::IsIncognitoEnabled(agent_extension->id(), profile()));

  scoped_refptr<const Extension> regular_extension =
      ExtensionBuilder("Regular Extension").Build();
  registrar()->AddExtension(regular_extension);
  ExtensionPrefs::Get(profile())->SetIsIncognitoEnabled(regular_extension->id(),
                                                        true);
  ASSERT_TRUE(util::IsIncognitoEnabled(regular_extension->id(), profile()));

  KeywordExtensionsDelegateImpl regular_delegate_impl(profile(),
                                                      keyword_provider.get());
  KeywordExtensionsDelegate* regular_delegate = &regular_delegate_impl;
  EXPECT_TRUE(regular_delegate->IsEnabledExtension(agent_extension->id()));
  EXPECT_TRUE(regular_delegate->IsEnabledExtension(regular_extension->id()));

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  KeywordExtensionsDelegateImpl incognito_delegate_impl(otr_profile,
                                                        keyword_provider.get());
  KeywordExtensionsDelegate* incognito_delegate = &incognito_delegate_impl;
  // Disabled in Incognito whenever kAgents is enabled, even when
  // kFeaturedAgentExtensionSearch is disabled; non-agent extensions are
  // unaffected.
  EXPECT_EQ(!expect_agent_blocked,
            incognito_delegate->IsEnabledExtension(agent_extension->id()));
  EXPECT_TRUE(incognito_delegate->IsEnabledExtension(regular_extension->id()));

  // Non-OTR non-regular profiles (such as Guest) follow the same gating.
  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  ASSERT_FALSE(guest_profile->IsOffTheRecord());
  ExtensionRegistry::Get(guest_profile.get())->AddEnabled(agent_extension);
  ExtensionRegistry::Get(guest_profile.get())->AddEnabled(regular_extension);
  KeywordExtensionsDelegateImpl guest_delegate_impl(guest_profile.get(),
                                                    keyword_provider.get());
  KeywordExtensionsDelegate* guest_delegate = &guest_delegate_impl;
  EXPECT_EQ(!expect_agent_blocked,
            guest_delegate->IsEnabledExtension(agent_extension->id()));
  EXPECT_TRUE(guest_delegate->IsEnabledExtension(regular_extension->id()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         KeywordExtensionsDelegateImplAgentTest,
                         testing::Combine(testing::Bool(), testing::Bool()));

}  // namespace

}  // namespace extensions
