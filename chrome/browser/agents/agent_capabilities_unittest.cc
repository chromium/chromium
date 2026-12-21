// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_capabilities.h"

#include <string_view>

#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {
namespace {

// An API from each namespace behind the tabs capability. tabs.sendMessage() is
// here because it runs no extension function, so the messaging code asks about
// it by this name.
constexpr std::string_view kTabsCapabilityApis[] = {
    "tabs.query",
    "tabs.sendMessage",
    "tabGroups.onCreated",
    "windows.getAll",
};

// APIs that no capability covers. "tabsFoo" only starts with the name of a
// namespace that the tabs capability covers.
constexpr std::string_view kOtherApis[] = {
    "agent.setConversations",
    "bookmarks.getTree",
    "runtime.sendMessage",
    "tabsFoo.bar",
};

scoped_refptr<const extensions::Extension> BuildAgent(
    const char* name = "agent") {
  return extensions::ExtensionBuilder(name)
      .SetManifestKey("agent", base::DictValue())
      .Build();
}

class AgentCapabilitiesTest : public testing::Test {
 protected:
  // Set the features before the task environment starts its threads.
  AgentCapabilitiesTest()
      : feature_list_({features::kAgents, extensions_features::kApiAgent}) {}

  void SetUp() override {
    agent_ = BuildAgent("agent");
    ASSERT_TRUE(extensions::AgentInfo::IsAgent(*agent_));
    other_agent_ = BuildAgent("other_agent");
    ASSERT_TRUE(extensions::AgentInfo::IsAgent(*other_agent_));
    ASSERT_NE(agent_->id(), other_agent_->id());
    extension_ = extensions::ExtensionBuilder("extension").Build();
    ASSERT_FALSE(extensions::AgentInfo::IsAgent(*extension_));

    extensions::ExtensionRegistry* registry =
        extensions::ExtensionRegistry::Get(&profile_);
    registry->AddEnabled(agent_);
    registry->AddEnabled(other_agent_);
    registry->AddEnabled(extension_);
  }

  Profile* profile() { return &profile_; }
  const extensions::Extension& agent() const { return *agent_; }
  const extensions::Extension& other_agent() const { return *other_agent_; }
  const extensions::Extension& extension() const { return *extension_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  scoped_refptr<const extensions::Extension> agent_;
  scoped_refptr<const extensions::Extension> other_agent_;
  scoped_refptr<const extensions::Extension> extension_;
};

TEST_F(AgentCapabilitiesTest, RevokingTabsDeniesItsApis) {
  // Agents have every capability by default.
  EXPECT_TRUE(HasCapability(profile(), agent().id(), Capability::kTabs));
  EXPECT_TRUE(HasCapability(profile(), other_agent().id(), Capability::kTabs));
  for (std::string_view api : kTabsCapabilityApis) {
    EXPECT_TRUE(IsApiAllowedForExtension(profile(), agent(), api)) << api;
  }

  SetCapability(profile(), agent().id(), Capability::kTabs, false);

  EXPECT_FALSE(HasCapability(profile(), agent().id(), Capability::kTabs));
  for (std::string_view api : kTabsCapabilityApis) {
    EXPECT_FALSE(IsApiAllowedForExtension(profile(), agent(), api)) << api;
  }
  // A namespace on its own is covered too.
  EXPECT_FALSE(IsApiAllowedForExtension(profile(), agent(), "tabs"));
  for (std::string_view api : kOtherApis) {
    EXPECT_TRUE(IsApiAllowedForExtension(profile(), agent(), api)) << api;
  }

  // Other agents are unaffected.
  EXPECT_TRUE(HasCapability(profile(), other_agent().id(), Capability::kTabs));
  for (std::string_view api : kTabsCapabilityApis) {
    EXPECT_TRUE(IsApiAllowedForExtension(profile(), other_agent(), api)) << api;
  }

  // Restoring the capability grants access again.
  SetCapability(profile(), agent().id(), Capability::kTabs, true);
  EXPECT_TRUE(HasCapability(profile(), agent().id(), Capability::kTabs));
  EXPECT_TRUE(IsApiAllowedForExtension(profile(), agent(), "tabs.query"));
}

// Capabilities only restrict agents. `SetCapability()` CHECKs for an agent, so
// write the pref directly to check that a stored value doesn't restrict other
// extensions.
TEST_F(AgentCapabilitiesTest, OtherExtensionsAreUnaffected) {
  extensions::ExtensionPrefs::Get(profile())->UpdateExtensionPref(
      extension().id(), "agent_allow_tab_access", base::Value(false));
  ASSERT_FALSE(HasCapability(profile(), extension().id(), Capability::kTabs));

  for (std::string_view api : kTabsCapabilityApis) {
    EXPECT_TRUE(IsApiAllowedForExtension(profile(), extension(), api)) << api;
  }
}

// The pref can outlive the Agents feature, for example when the feature is
// turned off again. It must not restrict anything then.
TEST(AgentCapabilitiesFeatureDisabledTest, NothingIsRevoked) {
  // Set the features before the task environment starts its threads.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({extensions_features::kApiAgent},
                                {features::kAgents});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<const extensions::Extension> agent = BuildAgent();
  ASSERT_TRUE(extensions::AgentInfo::IsAgent(*agent));
  extensions::ExtensionRegistry::Get(&profile)->AddEnabled(agent);

  SetCapability(&profile, agent->id(), Capability::kTabs, false);
  bool stored_allowed = true;
  ASSERT_TRUE(extensions::ExtensionPrefs::Get(&profile)->ReadPrefAsBoolean(
      agent->id(), "agent_allow_tab_access", &stored_allowed));
  ASSERT_FALSE(stored_allowed);

  EXPECT_TRUE(HasCapability(&profile, agent->id(), Capability::kTabs));
  EXPECT_TRUE(IsApiAllowedForExtension(&profile, *agent, "tabs.query"));
}

}  // namespace
}  // namespace agents
