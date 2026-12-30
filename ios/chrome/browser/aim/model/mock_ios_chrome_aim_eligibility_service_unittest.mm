// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/aim/model/mock_ios_chrome_aim_eligibility_service.h"

#import <cstdint>
#import <memory>
#import <utility>
#import <vector>

#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/omnibox_proto/searchbox_config.pb.h"
#import "third_party/omnibox_proto/tool_config.pb.h"
#import "third_party/omnibox_proto/tool_mode.pb.h"
#import "third_party/omnibox_proto/tool_rule.pb.h"

namespace {

using ::testing::ElementsAre;

class MockIOSChromeAimEligibilityServiceTest : public PlatformTest {
 protected:
  MockIOSChromeAimEligibilityServiceTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    service_ = MockIOSChromeAimEligibilityService::CreateTestingProfileService(
        *profile_);
  }

  std::vector<int32_t> ConfiguredToolKeys() const {
    std::vector<int32_t> keys;
    const omnibox::SearchboxConfig* config = service_->GetSearchboxConfig();
    if (!config) {
      return keys;
    }
    for (const omnibox::ToolConfig& tool_config : config->tool_configs()) {
      keys.push_back(tool_config.tool_key());
    }
    return keys;
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<MockIOSChromeAimEligibilityService> service_;
};

// Tests that default initialization and `ResetDefaultTools()` populate
// `tool_key` on each default `ToolConfig` and `ToolRule`, as well as deprecated
// `ToolConfig.tool`.
TEST_F(MockIOSChromeAimEligibilityServiceTest,
       DefaultToolsPopulateToolKeyAndLegacyTool) {
  const omnibox::SearchboxConfig* config = service_->GetSearchboxConfig();
  ASSERT_NE(config, nullptr);
  ASSERT_EQ(config->tool_configs_size(), 3);

  const std::vector<omnibox::ToolMode> expected_tools = {
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
      omnibox::ToolMode::TOOL_MODE_CANVAS,
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
  };
  for (size_t i = 0; i < expected_tools.size(); ++i) {
    const omnibox::ToolConfig& tool_config = config->tool_configs(i);
    EXPECT_EQ(tool_config.tool_key(), expected_tools[i]);
    EXPECT_EQ(tool_config.tool(), expected_tools[i]);
    EXPECT_EQ(tool_config.rule().tool_key(), expected_tools[i]);
  }

  service_->config().clear_tool_configs();
  service_->ResetDefaultTools();
  EXPECT_THAT(ConfiguredToolKeys(),
              ElementsAre(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                          omnibox::ToolMode::TOOL_MODE_CANVAS,
                          omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH));
}

// Tests that `SetToolEnabled()` disables and re-enables tools without leaving
// duplicates, including when an existing `ToolConfig` only sets `tool_key`.
TEST_F(MockIOSChromeAimEligibilityServiceTest,
       SetToolEnabledMatchesToolKeyWithoutDuplicates) {
  service_->SetToolEnabled(omnibox::ToolMode::TOOL_MODE_CANVAS, false);
  EXPECT_THAT(ConfiguredToolKeys(),
              ElementsAre(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                          omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH));

  service_->SetToolEnabled(omnibox::ToolMode::TOOL_MODE_CANVAS, true);
  EXPECT_THAT(ConfiguredToolKeys(),
              ElementsAre(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                          omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                          omnibox::ToolMode::TOOL_MODE_CANVAS));

  // Replace the Canvas config with a `tool_key`-only entry (legacy `tool` left
  // unset) and verify `SetToolEnabled()` still removes and replaces it cleanly.
  service_->config().clear_tool_configs();
  service_->config().add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_CANVAS);

  service_->SetToolEnabled(omnibox::ToolMode::TOOL_MODE_CANVAS, false);
  EXPECT_TRUE(ConfiguredToolKeys().empty());

  service_->config().add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_CANVAS);
  service_->SetToolEnabled(omnibox::ToolMode::TOOL_MODE_CANVAS, true);
  ASSERT_THAT(ConfiguredToolKeys(),
              ElementsAre(omnibox::ToolMode::TOOL_MODE_CANVAS));
  const omnibox::ToolConfig& canvas_config =
      service_->GetSearchboxConfig()->tool_configs(0);
  EXPECT_EQ(canvas_config.tool_key(), omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_EQ(canvas_config.tool(), omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_EQ(canvas_config.rule().tool_key(),
            omnibox::ToolMode::TOOL_MODE_CANVAS);
}

}  // namespace
