// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/promos/cross_device_signin_qr_promo_bubble_controller.h"

#include <memory>
#include <utility>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/mock_signin_ui_delegate.h"
#include "chrome/browser/signin/signin_ui_util.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/autofill/bubble_controller_base.h"
#include "chrome/browser/ui/autofill/bubble_manager.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;

class MockOtherBubbleController : public autofill::BubbleControllerBase {
 public:
  explicit MockOtherBubbleController(autofill::BubbleType bubble_type)
      : bubble_type_(bubble_type) {
    ON_CALL(*this, ShowBubble).WillByDefault([this]() { is_showing_ = true; });
    ON_CALL(*this, HideBubble).WillByDefault([this](bool) {
      is_showing_ = false;
    });
    ON_CALL(*this, IsShowingBubble).WillByDefault([this]() {
      return is_showing_;
    });
    ON_CALL(*this, CanBeReshown).WillByDefault(Return(true));
    ON_CALL(*this, ShouldReshowOnTabVisible).WillByDefault(Return(true));
    ON_CALL(*this, GetBubbleType).WillByDefault(Return(bubble_type_));
    ON_CALL(*this, GetBubbleControllerBaseWeakPtr).WillByDefault([this]() {
      return weak_ptr_factory_.GetWeakPtr();
    });
  }
  ~MockOtherBubbleController() override = default;

  MOCK_METHOD(void, ShowBubble, (), (override));
  MOCK_METHOD(void, HideBubble, (bool), (override));
  MOCK_METHOD(void, OnBubbleDiscarded, (), (override));
  MOCK_METHOD(autofill::BubbleType, GetBubbleType, (), (const, override));
  MOCK_METHOD(bool, IsShowingBubble, (), (const, override));
  MOCK_METHOD(bool, IsMouseHovered, (), (const, override));
  MOCK_METHOD(bool, CanBeReshown, (), (const, override));
  MOCK_METHOD(bool, ShouldReshowOnTabVisible, (), (const, override));
  MOCK_METHOD(base::WeakPtr<autofill::BubbleControllerBase>,
              GetBubbleControllerBaseWeakPtr,
              (),
              (override));

 private:
  const autofill::BubbleType bubble_type_;
  bool is_showing_ = false;
  base::WeakPtrFactory<autofill::BubbleControllerBase> weak_ptr_factory_{this};
};

class FakeTabInterface : public tabs::MockTabInterface {
 public:
  FakeTabInterface(TestingProfile* profile,
                   BrowserWindowInterface* browser_window)
      : browser_window_(browser_window),
        web_contents_factory_(
            std::make_unique<content::TestWebContentsFactory>()),
        web_contents_(web_contents_factory_->CreateWebContents(profile)) {
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents_, this);
  }
  ~FakeTabInterface() override = default;

  ui::UnownedUserDataHost& GetUnownedUserDataHost() override {
    return unowned_user_data_host_;
  }
  const ui::UnownedUserDataHost& GetUnownedUserDataHost() const override {
    return unowned_user_data_host_;
  }
  BrowserWindowInterface* GetBrowserWindowInterface() override {
    return browser_window_;
  }
  const BrowserWindowInterface* GetBrowserWindowInterface() const override {
    return browser_window_;
  }
  content::WebContents* GetContents() const override { return web_contents_; }
  bool IsActivated() const override { return is_activated_; }

  base::CallbackListSubscription RegisterDidActivate(
      base::RepeatingCallback<void(TabInterface*)>) override {
    return {};
  }
  base::CallbackListSubscription RegisterWillDeactivate(
      base::RepeatingCallback<void(TabInterface*)>) override {
    return {};
  }
  base::CallbackListSubscription RegisterWillDiscardContents(
      WillDiscardContentsCallback) override {
    return {};
  }

  void Deactivate() { is_activated_ = false; }
  void ClearBrowserWindow() { browser_window_ = nullptr; }

 private:
  raw_ptr<BrowserWindowInterface> browser_window_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  std::unique_ptr<content::TestWebContentsFactory> web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_;
  bool is_activated_ = true;
};

class CrossDeviceSigninQrPromoBubbleControllerTest : public testing::Test {
 public:
  CrossDeviceSigninQrPromoBubbleControllerTest() {
    scoped_feature_list_.InitWithFeatures(
        {switches::kCrossDeviceSigninFromDesktop,
         switches::kCrossDeviceSigninFromDesktopFollowup},
        {});
  }

  void SetUp() override {
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());

    DeviceInfoSyncServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::FakeDeviceInfoSyncService>();
            }));
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));

    ON_CALL(browser_window_, GetProfile())
        .WillByDefault(Return(profile_.get()));

    tab_ = std::make_unique<FakeTabInterface>(profile_.get(), &browser_window_);
    bubble_manager_ = autofill::BubbleManager::Create(tab_.get());
    promo_controller_ =
        std::make_unique<CrossDeviceSigninQrPromoBubbleController>(*tab_);

    identity_test_env_adaptor_->identity_test_env()
        ->MakePrimaryAccountAvailable("test@gmail.com",
                                      signin::ConsentLevel::kSignin);
    static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_.get()))
        ->GetUserSettings()
        ->SetSelectedType(syncer::UserSelectableType::kPasswords, true);
  }

  void TearDown() override {
    promo_controller_.reset();
    bubble_manager_.reset();
    tab_.reset();
    identity_test_env_adaptor_.reset();
    profile_.reset();
  }

 protected:
  CrossDeviceSigninQrPromoBubbleController* controller() {
    return CrossDeviceSigninQrPromoBubbleController::From(tab_.get());
  }

  autofill::BubbleManager& bubble_manager() { return *bubble_manager_; }
  FakeTabInterface& tab() { return *tab_; }
  TestingProfile* profile() { return profile_.get(); }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  NiceMock<MockBrowserWindowInterface> browser_window_;
  std::unique_ptr<FakeTabInterface> tab_;
  std::unique_ptr<autofill::BubbleManager> bubble_manager_;
  std::unique_ptr<CrossDeviceSigninQrPromoBubbleController> promo_controller_;
  testing::StrictMock<signin_ui_util::MockSigninUiDelegate>
      mock_signin_ui_delegate_;
  base::AutoReset<signin_ui_util::SigninUiDelegate*> delegate_auto_reset_{
      signin_ui_util::SetSigninUiDelegateForTesting(&mock_signin_ui_delegate_)};
};

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       MaybeShowOpensQrBubbleAndLogsMetricsOnce) {
  base::HistogramTester histogram_tester;
  base::OnceClosure on_closed;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window_, _, _,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, _))
      .WillOnce(MoveArg<2>(&on_closed));

  ASSERT_EQ(controller(),
            CrossDeviceSigninQrPromoBubbleController::FromWebContents(
                tab().GetContents()));
  bool prepared = false;
  EXPECT_TRUE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce([](bool* prepared) { *prepared = true; }, &prepared)));
  EXPECT_TRUE(prepared);
  EXPECT_TRUE(controller()->IsShowingBubble());
  EXPECT_EQ(controller()->GetBubbleType(),
            autofill::BubbleType::kCrossDeviceSigninPromo);
  EXPECT_FALSE(controller()->CanBeReshown());
  EXPECT_FALSE(controller()->ShouldReshowOnTabVisible());
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShownCount.PasswordSave", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Bubble.RequestShow",
      autofill::BubbleType::kCrossDeviceSigninPromo, 1);

  ASSERT_TRUE(on_closed);
  std::move(on_closed).Run();
  EXPECT_FALSE(controller()->IsShowingBubble());
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       MaybeShowDisabledFeatureDoesNotTouchBubbleManager) {
  base::test::ScopedFeatureList disable_followup;
  disable_followup.InitAndDisableFeature(
      switches::kCrossDeviceSigninFromDesktopFollowup);
  base::HistogramTester histogram_tester;

  bool prepared = false;
  EXPECT_FALSE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce([](bool* prepared) { *prepared = true; }, &prepared)));
  EXPECT_FALSE(prepared);
  EXPECT_FALSE(controller()->IsShowingBubble());
  // Control arm still records eligibility metrics, without requesting
  // `BubbleManager`.
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
  histogram_tester.ExpectTotalCount("Autofill.Bubble.RequestShow", 0);
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       MaybeShowInactiveTabReturnsFalseWithoutLogging) {
  base::HistogramTester histogram_tester;
  tab().Deactivate();

  bool prepared = false;
  EXPECT_FALSE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce([](bool* prepared) { *prepared = true; }, &prepared)));
  EXPECT_FALSE(prepared);
  EXPECT_FALSE(controller()->IsShowingBubble());
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave", 0);
  histogram_tester.ExpectTotalCount("Autofill.Bubble.RequestShow", 0);
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       HigherPriorityBubblePreemptsQrPromoWithoutRequeueing) {
  base::OnceClosure on_closed;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window_, _, _,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, _))
      .WillOnce(MoveArg<2>(&on_closed));
  ASSERT_TRUE(
      controller()->MaybeShow(CrossDeviceSigninPromoEntryPoint::kPasswordSave));

  NiceMock<MockOtherBubbleController> address_controller(
      autofill::BubbleType::kSaveUpdateAddress);
  EXPECT_CALL(address_controller, ShowBubble());
  bubble_manager().RequestShowController(address_controller,
                                         /*force_show=*/false);
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_TRUE(address_controller.IsShowingBubble());
  EXPECT_FALSE(bubble_manager().HasPendingBubbleOfSameType(
      autofill::BubbleType::kCrossDeviceSigninPromo));

  // Late deferred `DeleteSoon()` close callback must not affect the preempting
  // bubble or re-trigger `BubbleManager`.
  std::move(on_closed).Run();
  EXPECT_TRUE(address_controller.IsShowingBubble());

  // Closing the preempting bubble must not re-show the QR promo.
  bubble_manager().OnBubbleHiddenByController(address_controller,
                                              /*show_next_bubble=*/true);
  EXPECT_FALSE(controller()->IsShowingBubble());
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       MaybeShowDoesNotPreemptUnrelatedLowerPriorityBubble) {
  base::HistogramTester histogram_tester;
  NiceMock<MockOtherBubbleController> offer_controller(
      autofill::BubbleType::kOfferNotification);
  bubble_manager().RequestShowController(offer_controller,
                                         /*force_show=*/false);
  ASSERT_TRUE(offer_controller.IsShowingBubble());

  // Neither a non-showing `replaced_bubble` nor a `replaced_bubble` showing
  // outside `BubbleManager` lifts the restriction while a different bubble
  // (`offer_controller`) is active in `BubbleManager`.
  NiceMock<MockOtherBubbleController> save_controller(
      autofill::BubbleType::kPassword);
  ASSERT_FALSE(save_controller.IsShowingBubble());

  EXPECT_CALL(offer_controller, HideBubble(_)).Times(0);
  bool prepared = false;
  EXPECT_FALSE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce([](bool* prepared) { *prepared = true; }, &prepared)));
  EXPECT_FALSE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce([](bool* prepared) { *prepared = true; }, &prepared),
      /*replaced_bubble=*/&save_controller));

  save_controller.ShowBubble();
  ASSERT_TRUE(save_controller.IsShowingBubble());
  EXPECT_FALSE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce([](bool* prepared) { *prepared = true; }, &prepared),
      /*replaced_bubble=*/&save_controller));

  EXPECT_FALSE(prepared);
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_TRUE(offer_controller.IsShowingBubble());
  histogram_tester.ExpectTotalCount(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave", 0);
  // Only the offer bubble requested `BubbleManager`.
  histogram_tester.ExpectUniqueSample("Autofill.Bubble.RequestShow",
                                      autofill::BubbleType::kOfferNotification,
                                      1);
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       MaybeShowReplacesActiveReplacedBubble) {
  base::HistogramTester histogram_tester;
  NiceMock<MockOtherBubbleController> save_controller(
      autofill::BubbleType::kPassword);
  NiceMock<MockOtherBubbleController> offer_controller(
      autofill::BubbleType::kOfferNotification);
  bubble_manager().RequestShowController(save_controller, /*force_show=*/false);
  bubble_manager().RequestShowController(offer_controller,
                                         /*force_show=*/false);
  ASSERT_TRUE(save_controller.IsShowingBubble());
  ASSERT_FALSE(offer_controller.IsShowingBubble());

  base::OnceClosure on_closed;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window_, _, _,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, _))
      .WillOnce(MoveArg<2>(&on_closed));
  // The queued offer bubble must not show in between the save bubble and the
  // promo.
  EXPECT_CALL(offer_controller, ShowBubble()).Times(0);
  EXPECT_TRUE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce(
          [](autofill::BubbleManager* manager,
             MockOtherBubbleController* save_controller) {
            save_controller->HideBubble(/*initiated_by_bubble_manager=*/false);
            manager->OnBubbleHiddenByController(*save_controller,
                                                /*show_next_bubble=*/false);
          },
          &bubble_manager(), &save_controller),
      /*replaced_bubble=*/&save_controller));
  EXPECT_TRUE(controller()->IsShowingBubble());
  EXPECT_FALSE(save_controller.IsShowingBubble());
  EXPECT_FALSE(offer_controller.IsShowingBubble());
  histogram_tester.ExpectUniqueSample(
      "Signin.CrossDeviceSigninPromo.ShouldShowResult.PasswordSave",
      CrossDeviceSigninPromoShouldShowResult::kCanShow, 1);
  testing::Mock::VerifyAndClearExpectations(&offer_controller);

  // Closing the promo shows the queued offer bubble, not the save bubble.
  EXPECT_CALL(offer_controller, ShowBubble());
  EXPECT_CALL(save_controller, ShowBubble()).Times(0);
  ASSERT_TRUE(on_closed);
  std::move(on_closed).Run();
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_TRUE(offer_controller.IsShowingBubble());
  EXPECT_FALSE(save_controller.IsShowingBubble());
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       SynchronousCloseDuringShowBubbleDrainsPendingQueue) {
  NiceMock<MockOtherBubbleController> save_controller(
      autofill::BubbleType::kSaveUpdateAddress);
  NiceMock<MockOtherBubbleController> offer_controller(
      autofill::BubbleType::kOfferNotification);

  bubble_manager().RequestShowController(save_controller, /*force_show=*/false);
  bubble_manager().RequestShowController(offer_controller,
                                         /*force_show=*/false);
  ASSERT_TRUE(save_controller.IsShowingBubble());
  ASSERT_FALSE(offer_controller.IsShowingBubble());

  // Simulate the QR bubble failing/closing synchronously inside `ShowBubble()`.
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window_, _, _,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, _))
      .WillOnce([](BrowserWindowInterface*, GURL, base::OnceClosure on_closed,
                   CrossDeviceSigninPromoEntryPoint,
                   base::OnceClosure) { std::move(on_closed).Run(); });

  EXPECT_CALL(offer_controller, ShowBubble());
  EXPECT_FALSE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce(
          [](autofill::BubbleManager* manager,
             MockOtherBubbleController* save_controller) {
            save_controller->HideBubble(/*initiated_by_bubble_manager=*/false);
            manager->OnBubbleHiddenByController(*save_controller,
                                                /*show_next_bubble=*/false);
          },
          &bubble_manager(), &save_controller),
      /*replaced_bubble=*/&save_controller));
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_TRUE(offer_controller.IsShowingBubble());
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       FailureToOpenDuringShowBubbleDrainsPendingQueue) {
  NiceMock<MockOtherBubbleController> save_controller(
      autofill::BubbleType::kSaveUpdateAddress);
  NiceMock<MockOtherBubbleController> offer_controller(
      autofill::BubbleType::kOfferNotification);

  bubble_manager().RequestShowController(save_controller, /*force_show=*/false);
  bubble_manager().RequestShowController(offer_controller,
                                         /*force_show=*/false);
  ASSERT_TRUE(save_controller.IsShowingBubble());
  ASSERT_FALSE(offer_controller.IsShowingBubble());

  // Clearing the primary account after eligibility was evaluated makes
  // `OpenCrossDeviceSigninQrPromoForAutofillBubble()` fail inside
  // `ShowBubble()` without opening the QR bubble (the strict
  // `mock_signin_ui_delegate_` expects no `ShowCrossDeviceSigninQrBubble()`).
  EXPECT_CALL(offer_controller, ShowBubble());
  EXPECT_FALSE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce(
          [](autofill::BubbleManager* manager,
             MockOtherBubbleController* save_controller,
             signin::IdentityTestEnvironment* identity_test_env) {
            save_controller->HideBubble(/*initiated_by_bubble_manager=*/false);
            manager->OnBubbleHiddenByController(*save_controller,
                                                /*show_next_bubble=*/false);
            identity_test_env->ClearPrimaryAccount();
          },
          &bubble_manager(), &save_controller,
          identity_test_env_adaptor_->identity_test_env()),
      /*replaced_bubble=*/&save_controller));
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_TRUE(offer_controller.IsShowingBubble());
  EXPECT_EQ(bubble_manager().GetActiveBubble(), &offer_controller);
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       MissingBrowserDuringShowBubbleDrainsPendingQueue) {
  NiceMock<MockOtherBubbleController> save_controller(
      autofill::BubbleType::kSaveUpdateAddress);
  NiceMock<MockOtherBubbleController> offer_controller(
      autofill::BubbleType::kOfferNotification);

  bubble_manager().RequestShowController(save_controller, /*force_show=*/false);
  bubble_manager().RequestShowController(offer_controller,
                                         /*force_show=*/false);
  ASSERT_TRUE(save_controller.IsShowingBubble());
  ASSERT_FALSE(offer_controller.IsShowingBubble());

  // The tab losing its browser window after eligibility was evaluated makes
  // `ShowBubble()` bail out without opening the QR bubble.
  EXPECT_CALL(offer_controller, ShowBubble());
  EXPECT_FALSE(controller()->MaybeShow(
      CrossDeviceSigninPromoEntryPoint::kPasswordSave,
      base::BindOnce(
          [](autofill::BubbleManager* manager,
             MockOtherBubbleController* save_controller,
             FakeTabInterface* tab) {
            save_controller->HideBubble(/*initiated_by_bubble_manager=*/false);
            manager->OnBubbleHiddenByController(*save_controller,
                                                /*show_next_bubble=*/false);
            tab->ClearBrowserWindow();
          },
          &bubble_manager(), &save_controller, &tab()),
      /*replaced_bubble=*/&save_controller));
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_TRUE(offer_controller.IsShowingBubble());
  EXPECT_EQ(bubble_manager().GetActiveBubble(), &offer_controller);
}

TEST_F(CrossDeviceSigninQrPromoBubbleControllerTest,
       PermanentEntryPointReplacementSynchronouslyClearsShowingState) {
  base::OnceClosure promo_on_closed;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window_, _, _,
                  CrossDeviceSigninPromoEntryPoint::kPasswordSave, _))
      .WillOnce(MoveArg<2>(&promo_on_closed));
  ASSERT_TRUE(
      controller()->MaybeShow(CrossDeviceSigninPromoEntryPoint::kPasswordSave));
  ASSERT_TRUE(controller()->IsShowingBubble());

  NiceMock<MockOtherBubbleController> offer_controller(
      autofill::BubbleType::kOfferNotification);
  EXPECT_CALL(offer_controller, ShowBubble()).Times(0);
  bubble_manager().RequestShowController(offer_controller,
                                         /*force_show=*/false);
  ASSERT_FALSE(offer_controller.IsShowingBubble());

  // Opening a permanent QR entry point (`kProfileMenu`) replaces the post-save
  // promo and must synchronously clear `IsShowingBubble()` (draining queued
  // bubbles) before deferred `DeleteSoon()` runs `promo_on_closed`.
  base::OnceClosure profile_menu_on_closed;
  EXPECT_CALL(mock_signin_ui_delegate_,
              ShowCrossDeviceSigninQrBubble(
                  &browser_window_, _, _,
                  CrossDeviceSigninPromoEntryPoint::kProfileMenu, _))
      .WillOnce(MoveArg<2>(&profile_menu_on_closed));
  EXPECT_CALL(offer_controller, ShowBubble());
  OpenSigninToPhoneQrCodeBubble(&browser_window_,
                                CrossDeviceSigninPromoEntryPoint::kProfileMenu,
                                base::DoNothing());
  EXPECT_FALSE(controller()->IsShowingBubble());
  EXPECT_TRUE(offer_controller.IsShowingBubble());
  EXPECT_TRUE(IsCrossDeviceSigninPromoBubbleOpen(profile()));

  // Subsequent `HideBubble()` or deferred `promo_on_closed` must not close the
  // replacement `kProfileMenu` bubble.
  controller()->HideBubble(/*initiated_by_bubble_manager=*/false);
  std::move(promo_on_closed).Run();
  EXPECT_TRUE(IsCrossDeviceSigninPromoBubbleOpen(profile()));

  std::move(profile_menu_on_closed).Run();
  EXPECT_FALSE(IsCrossDeviceSigninPromoBubbleOpen(profile()));
}

}  // namespace
