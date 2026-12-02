// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/password_manager/notification_cards/passkey_unlock_promo.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/webui/password_manager/notification_card.h"
#include "chrome/browser/webauthn/passkey_unlock_manager.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/sync/test/test_sync_service.h"
#include "device/fido/public/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using testing::Return;

class MockPasskeyUnlockManager : public webauthn::PasskeyUnlockManager {
 public:
  MOCK_METHOD(bool, ShouldDisplayErrorUi, (), (const, override));
};

class PasskeyUnlockPromoTestBase : public testing::Test {
 protected:
  explicit PasskeyUnlockPromoTestBase(bool use_identity_error_ui)
      : use_identity_error_ui_(use_identity_error_ui) {
    InitFeatureList(/*enable_promo=*/true);
  }

  void InitFeatureList(std::optional<bool> enable_promo) {
    scoped_feature_list_.Reset();
    std::vector<std::string_view> enable_features;
    std::vector<std::string_view> disable_features;
    (use_identity_error_ui_ ? enable_features : disable_features)
        .push_back(device::kPasskeyUnlockIdentityErrorUi.name);
    if (enable_promo.has_value()) {
      (*enable_promo ? enable_features : disable_features)
          .push_back(password_manager::features::kPasskeyUnlockPromo.name);
    }

    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->InitFromCommandLine(base::JoinString(enable_features, ","),
                                      base::JoinString(disable_features, ","));
    feature_list->EnableRuntimeMutability(
        password_manager::features::kPasskeyUnlockPromo, base::DoNothing());
    scoped_feature_list_.InitWithFeatureList(std::move(feature_list));
  }

  void SetErrorUiNeeded() {
    if (use_identity_error_ui_) {
      sync_service_.SetPasskeysLocked(true);
    } else {
      ON_CALL(mock_passkey_unlock_manager_, ShouldDisplayErrorUi())
          .WillByDefault(Return(true));
    }
  }

  bool use_identity_error_ui() const { return use_identity_error_ui_; }

  base::test::ScopedFeatureList& scoped_feature_list() {
    return scoped_feature_list_;
  }

  MockPasskeyUnlockManager* passkey_unlock_manager() {
    return &mock_passkey_unlock_manager_;
  }

  syncer::TestSyncService* sync_service() { return &sync_service_; }

 private:
  const bool use_identity_error_ui_;
  base::test::ScopedFeatureList scoped_feature_list_;
  testing::NiceMock<MockPasskeyUnlockManager> mock_passkey_unlock_manager_;
  syncer::TestSyncService sync_service_;
};

class PasskeyUnlockPromoTest : public PasskeyUnlockPromoTestBase,
                               public testing::WithParamInterface<bool> {
 protected:
  PasskeyUnlockPromoTest() : PasskeyUnlockPromoTestBase(GetParam()) {}
};

class PasskeyUnlockPromoLegacyTest : public PasskeyUnlockPromoTestBase {
 protected:
  PasskeyUnlockPromoLegacyTest()
      : PasskeyUnlockPromoTestBase(/*use_identity_error_ui=*/false) {}
};

class PasskeyUnlockPromoIdentityErrorUiTest
    : public PasskeyUnlockPromoTestBase {
 protected:
  PasskeyUnlockPromoIdentityErrorUiTest()
      : PasskeyUnlockPromoTestBase(/*use_identity_error_ui=*/true) {}
};

TEST_P(PasskeyUnlockPromoTest, PromoCardProperties) {
  auto promo = std::make_unique<PasskeyUnlockPromo>(passkey_unlock_manager(),
                                                    sync_service());

  EXPECT_EQ(promo->GetCardID(), password_manager::kPasskeyUnlockPromoId);
  EXPECT_EQ(promo->GetNotificationCardType(),
            password_manager::NotificationCardType::kPasskeyUnlock);
  EXPECT_EQ(promo->GetNotificationSeverity(),
            password_manager::NotificationSeverity::kPromo);
  EXPECT_TRUE(promo->IsDismissible());
  EXPECT_FALSE(promo->GetTitle().empty());
  EXPECT_FALSE(promo->GetDescription().empty());
  EXPECT_FALSE(promo->GetActionButtonText().empty());
}

TEST_P(PasskeyUnlockPromoTest, ShouldShowCardWhenErrorUiNeeded) {
  SetErrorUiNeeded();
  if (use_identity_error_ui()) {
    EXPECT_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi()).Times(0);
  }

  auto promo = std::make_unique<PasskeyUnlockPromo>(passkey_unlock_manager(),
                                                    sync_service());

  // Should show when not dismissed, even if shown many times.
  password_manager::NotificationCardPrefState state{
      .was_dismissed = false,
      .number_of_times_shown = 50,
  };
  EXPECT_TRUE(promo->ShouldShowCard(state));
}

TEST_P(PasskeyUnlockPromoTest, ShouldNotShowCardWhenDismissed) {
  SetErrorUiNeeded();
  auto promo = std::make_unique<PasskeyUnlockPromo>(passkey_unlock_manager(),
                                                    sync_service());

  password_manager::NotificationCardPrefState state{.was_dismissed = true};
  EXPECT_FALSE(promo->ShouldShowCard(state));
}

TEST_P(PasskeyUnlockPromoTest, ShouldNotShowCardWhenNoError) {
  if (use_identity_error_ui()) {
    sync_service()->SetPasskeysLocked(false);
    ON_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi())
        .WillByDefault(Return(true));
  } else {
    sync_service()->SetPasskeysLocked(true);
    ON_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi())
        .WillByDefault(Return(false));
  }

  auto promo = std::make_unique<PasskeyUnlockPromo>(passkey_unlock_manager(),
                                                    sync_service());
  EXPECT_FALSE(
      promo->ShouldShowCard(password_manager::NotificationCardPrefState{}));
}

TEST_P(PasskeyUnlockPromoTest, ShouldNotShowWhenFeatureDisabled) {
  InitFeatureList(/*enable_promo=*/false);
  SetErrorUiNeeded();

  auto promo = std::make_unique<PasskeyUnlockPromo>(passkey_unlock_manager(),
                                                    sync_service());
  EXPECT_FALSE(
      promo->ShouldShowCard(password_manager::NotificationCardPrefState{}));
}

TEST_P(PasskeyUnlockPromoTest, ShouldShowCardMutatedAtRuntime) {
  InitFeatureList(/*enable_promo=*/std::nullopt);
  SetErrorUiNeeded();

  auto promo = std::make_unique<PasskeyUnlockPromo>(passkey_unlock_manager(),
                                                    sync_service());

  // 1. Initially disabled: card is not shown.
  EXPECT_FALSE(
      promo->ShouldShowCard(password_manager::NotificationCardPrefState{}));

  // 2. Mutate disabled -> enabled at runtime: card is shown.
  scoped_feature_list().MutateRuntimeMutableFeature(
      password_manager::features::kPasskeyUnlockPromo, true);
  EXPECT_TRUE(
      promo->ShouldShowCard(password_manager::NotificationCardPrefState{}));

  // 3. Mutate enabled -> disabled at runtime: card is hidden again.
  scoped_feature_list().MutateRuntimeMutableFeature(
      password_manager::features::kPasskeyUnlockPromo, false);
  EXPECT_FALSE(
      promo->ShouldShowCard(password_manager::NotificationCardPrefState{}));
}

INSTANTIATE_TEST_SUITE_P(All,
                         PasskeyUnlockPromoTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info)
                             -> std::string {
                           return info.param ? "IdentityErrorUi" : "Legacy";
                         });

TEST_F(PasskeyUnlockPromoLegacyTest, ShouldNotShowWhenNullManager) {
  sync_service()->SetPasskeysLocked(true);
  auto promo = std::make_unique<PasskeyUnlockPromo>(nullptr, sync_service());
  EXPECT_FALSE(
      promo->ShouldShowCard(password_manager::NotificationCardPrefState{}));
}

TEST_F(PasskeyUnlockPromoIdentityErrorUiTest,
       ShouldNotShowCardWhenHigherPrioritySyncError) {
  sync_service()->SetPasskeysLocked(true);
  sync_service()->SetPassphraseRequired();

  auto promo = std::make_unique<PasskeyUnlockPromo>(passkey_unlock_manager(),
                                                    sync_service());
  ON_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi())
      .WillByDefault(Return(true));

  EXPECT_FALSE(
      promo->ShouldShowCard(password_manager::NotificationCardPrefState{}));
}

TEST_F(PasskeyUnlockPromoIdentityErrorUiTest,
       ShouldNotShowCardWhenNullSyncService) {
  auto promo =
      std::make_unique<PasskeyUnlockPromo>(passkey_unlock_manager(), nullptr);
  ON_CALL(*passkey_unlock_manager(), ShouldDisplayErrorUi())
      .WillByDefault(Return(true));

  EXPECT_FALSE(
      promo->ShouldShowCard(password_manager::NotificationCardPrefState{}));
}

}  // namespace
