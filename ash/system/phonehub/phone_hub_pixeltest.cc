// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/public/cpp/test/shell_test_api.h"
#include "ash/shelf/shelf.h"
#include "ash/system/phonehub/phone_hub_tray.h"
#include "ash/system/status_area_widget.h"
#include "ash/system/tray/tray_background_view.h"
#include "ash/test/ash_test_base.h"
#include "ash/test/ash_test_helper.h"
#include "ash/test/ash_test_util.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "base/memory/raw_ptr.h"
#include "chromeos/ash/components/phonehub/fake_phone_hub_manager.h"
#include "chromeos/ash/components/phonehub/phone_model_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"

namespace ash {

namespace {

constexpr char16_t kPhoneName[] = u"Fake Phone Name";
constexpr phonehub::FeatureStatus kFeatureStatuses[] = {
    phonehub::FeatureStatus::kEnabledAndConnecting,
    phonehub::FeatureStatus::kEnabledAndConnected,
    phonehub::FeatureStatus::kEnabledButDisconnected,
    phonehub::FeatureStatus::kUnavailableBluetoothOff};

const char* GetNameForFeatureStatus(phonehub::FeatureStatus status) {
  switch (status) {
    case phonehub::FeatureStatus::kEnabledAndConnecting:
      return "EnabledAndConnecting";
    case phonehub::FeatureStatus::kEnabledAndConnected:
      return "EnabledAndConnected";
    case phonehub::FeatureStatus::kEnabledButDisconnected:
      return "EnabledButDisconnected";
    case phonehub::FeatureStatus::kUnavailableBluetoothOff:
      return "BluetoothOff";
    default:
      return "Other";
  }
}

}  // namespace

// Pixel tests for ChromeOS Phone Hub. This relates to the Phone Hub tray icon
// on the shelf and the Phone Hub bubble opened upon clicking that icon.
class PhoneHubPixelTest : public AshTestBase {
 public:
  // AshTestBase:
  void SetUp() override {
    AshTestBase::SetUp();

    phone_hub_tray_ =
        GetPrimaryShelf()->GetStatusAreaWidget()->phone_hub_tray();
    phone_hub_tray_->SetPhoneHubManager(&phone_hub_manager_);

    // Disable animations to prevent screenshot mismatch.
    gfx::ScopedAnimationDurationScaleMode duration_mode(
        gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  }

  // AshTestBase:
  void TearDown() override {
    phone_hub_tray_ = nullptr;
    AshTestBase::TearDown();
  }

  PhoneHubTray* GetPhoneHubTray() { return phone_hub_tray_; }

  phonehub::FakeFeatureStatusProvider* GetFeatureStatusProvider() {
    return phone_hub_manager_.fake_feature_status_provider();
  }

  void SetFakePhoneStatusModel() {
    phone_hub_manager_.mutable_phone_model()->SetPhoneStatusModel(
        phonehub::CreateFakePhoneStatusModel());
    phone_hub_manager_.mutable_phone_model()->SetPhoneName(kPhoneName);
  }

 protected:
  raw_ptr<PhoneHubTray> phone_hub_tray_ = nullptr;
  phonehub::FakePhoneHubManager phone_hub_manager_;
};

// Parameterized test fixture to set up Pixel Tests when the shelf alignment is
// changed and different Feature States for Phone Hub.
using PhoneHubParameterizedPixelTest =
    AshPixelTestBaseT<PhoneHubPixelTest, phonehub::FeatureStatus>;

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    PhoneHubParameterizedPixelTest,
    pixel_test::CombineVariants(pixel_test::VariantBuilder()
                                    .WithSystemBlur()
                                    .WithShelfAlignments()
                                    .Build(),
                                testing::ValuesIn(kFeatureStatuses)),
    GetNameForFeatureStatus);

TEST_P(PhoneHubParameterizedPixelTest, PhoneHubTrayOnShelf) {
  GetFeatureStatusProvider()->SetStatus(GetExtraParam());

  GetPhoneHubTray()->SetIsActive(true);

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "phone_hub_tray", /*revision_number=*/0, GetPhoneHubTray()));
}

// TODO(b:383384907) disable animations before enabling this test.
TEST_P(PhoneHubParameterizedPixelTest,
       DISABLED_PhoneHubBubbleOpenedNoPermissions) {
  const phonehub::FeatureStatus feature_status = GetExtraParam();
  if (feature_status == phonehub::FeatureStatus::kEnabledAndConnected) {
    SetFakePhoneStatusModel();
  }
  GetFeatureStatusProvider()->SetStatus(feature_status);

  auto* phone_hub_tray = GetPhoneHubTray();
  phone_hub_tray->SetIsActive(true);
  LeftClickOn(phone_hub_tray);

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "phone_hub_bubble", /*revision_number=*/0, phone_hub_tray,
      phone_hub_tray->GetBubbleView()));
}

}  // namespace ash
