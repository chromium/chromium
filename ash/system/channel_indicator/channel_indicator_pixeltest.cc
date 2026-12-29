// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "ash/public/cpp/shelf_types.h"
#include "ash/shelf/shelf.h"
#include "ash/shell.h"
#include "ash/system/status_area_widget.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "ash/test_shell_delegate.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "components/session_manager/session_manager_types.h"
#include "components/version_info/channel.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {

std::string ChannelToString(version_info::Channel channel) {
  switch (channel) {
    case version_info::Channel::BETA:
      return "Beta";
    case version_info::Channel::DEV:
      return "Dev";
    case version_info::Channel::CANARY:
      return "Canary";
    case version_info::Channel::STABLE:
    case version_info::Channel::UNKNOWN:
      NOTREACHED();
  }
}

}  // namespace

struct ChannelIndicatorPixelTestParams {
  version_info::Channel channel = version_info::Channel::BETA;
  bool is_logged_in = false;
};

// Pixel tests for the channel indicator in the status area.
class ChannelIndicatorPixelTest
    : public AshPixelTestWithParamsBase<ChannelIndicatorPixelTestParams> {
 public:
  ChannelIndicatorPixelTest() = default;

  // AshPixelTestWithParamsBase:
  void SetUpInitParams(AshTestHelper::InitParams& init_params) override {
    AshPixelTestWithParamsBase::SetUpInitParams(init_params);
    // Instantiate a `TestShellDelegate` with the channel set to our param.
    std::unique_ptr<TestShellDelegate> shell_delegate =
        std::make_unique<TestShellDelegate>();
    shell_delegate->set_channel(GetExtraParam().channel);
    init_params.delegate = std::move(shell_delegate);
  }

  void SetUp() override {
    AshPixelTestWithParamsBase::SetUp();
    GetSessionControllerClient()->SetSessionState(
        GetExtraParam().is_logged_in
            ? session_manager::SessionState::ACTIVE
            : session_manager::SessionState::LOGIN_PRIMARY);
  }
};

const version_info::Channel kVersions[] = {version_info::Channel::BETA,
                                           version_info::Channel::DEV,
                                           version_info::Channel::CANARY};

// Run the test below for each combination of blur, shelf alignment, channel,
// and login state.
INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    ChannelIndicatorPixelTest,
    pixel_test::CombineVariants(
        pixel_test::VariantBuilder()
            .WithSystemBlur()
            .WithShelfAlignments({ShelfAlignment::kBottom,
                                  ShelfAlignment::kRight})
            .Build(),
        pixel_test::ParamBuilder<ChannelIndicatorPixelTestParams>()
            .With(&ChannelIndicatorPixelTestParams::channel, kVersions)
            .WithBool(&ChannelIndicatorPixelTestParams::is_logged_in)
            .Build()),
    [](const ChannelIndicatorPixelTestParams& params) {
      return base::StrCat({
          ChannelToString(params.channel),
          params.is_logged_in ? "_LoggedIn" : "_LoggedOut",
      });
    });

TEST_P(ChannelIndicatorPixelTest, ChannelIndicatorArea) {
  // The shelf can not be vertical on the login screen so skip this case.
  if (GetPixelTestInitParams().shelf_alignment != ShelfAlignment::kBottom &&
      !GetExtraParam().is_logged_in) {
    GTEST_SKIP();
  }

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "channel_indicator", /*revision_number=*/0,
      GetPrimaryShelf()->GetStatusAreaWidget()));
}

}  // namespace ash
