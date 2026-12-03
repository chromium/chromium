// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service.h"

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {
namespace {

class AgentServiceTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(AgentServiceTest, FactoryReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAgents);

  TestingProfile profile;
  EXPECT_EQ(nullptr, AgentServiceFactory::GetForProfile(&profile));
}

TEST_F(AgentServiceTest, FactoryReturnsServiceWhenFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAgents);

  TestingProfile profile;
  EXPECT_NE(nullptr, AgentServiceFactory::GetForProfile(&profile));
}

}  // namespace
}  // namespace agents
