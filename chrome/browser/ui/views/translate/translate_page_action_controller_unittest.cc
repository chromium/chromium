// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/translate/translate_page_action_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/test_support/mock_page_action_controller.h"
#include "chrome/browser/ui/page_action/test_support/noop_page_action_metrics_recorder.h"
#include "chrome/browser/ui/page_action/test_support/test_page_action_properties_provider.h"
#include "chrome/browser/ui/translate/translate_controller.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/translate/core/browser/language_state.h"
#include "components/translate/core/browser/mock_translate_metrics_logger.h"
#include "components/translate/core/browser/translate_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace {

using ::testing::_;
using ::testing::InSequence;
using ::testing::Return;

class MockTranslateController : public TranslateController {
 public:
  MOCK_METHOD(views::Widget*,
              ShowTranslateBubble,
              (content::WebContents*,
               views::BubbleAnchor,
               std::optional<ui::ElementIdentifier>,
               translate::TranslateStep,
               const std::string&,
               const std::string&,
               translate::TranslateErrors,
               bool),
              (override));
  MOCK_METHOD(void,
              StartPartialTranslate,
              (const std::string&, const std::string&, const std::u16string&),
              (override));
  MOCK_METHOD(void, CloseBubble, (), (override));
  MOCK_METHOD(TranslateBubbleView*, GetTranslateBubble, (), (const, override));
  MOCK_METHOD(PartialTranslateBubbleView*,
              GetPartialTranslateBubble,
              (),
              (const, override));
};

class TranslatePageActionControllerTest : public testing::Test {
 public:
  TranslatePageActionControllerTest() = default;
  ~TranslatePageActionControllerTest() override = default;

  void SetUp() override {
    actions::ActionManager::GetForTesting().ResetActions();

    ON_CALL(browser_window_interface_, GetProfile())
        .WillByDefault(Return(&profile_));

    actions::ActionItem* root_action_item = nullptr;
    actions::ActionManager::GetForTesting().AddAction(
        actions::ActionItem::Builder()
            .CopyAddressTo(&root_action_item)
            .AddChild(actions::ActionItem::Builder()
                          .SetActionId(kActionShowTranslate)
                          .SetVisible(true)
                          .SetEnabled(false)
                          .CopyAddressTo(&translate_action_item_))
            .Build());
    browser_actions_ =
        std::make_unique<BrowserActions>(&browser_window_interface_);
    browser_actions_->set_root_action_item_for_testing(root_action_item);
    translate_controller_ =
        std::make_unique<testing::NiceMock<MockTranslateController>>();
    scoped_translate_controller_ =
        std::make_unique<ui::ScopedUnownedUserData<TranslateController>>(
            browser_window_interface_.GetUnownedUserDataHost(),
            *translate_controller_);

    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    ChromeTranslateClient::CreateForWebContents(web_contents_.get());

    tab_interface_ = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*tab_interface_, GetContents())
        .WillByDefault(Return(web_contents_.get()));
    ON_CALL(*tab_interface_, GetBrowserWindowInterface())
        .WillByDefault(Return(&browser_window_interface_));
    ON_CALL(*tab_interface_, RegisterWillDiscardContents(_))
        .WillByDefault(
            [this](tabs::TabInterface::WillDiscardContentsCallback callback) {
              return will_discard_contents_callbacks_.Add(std::move(callback));
            });

    SetUpPageActionController();

    controller_ =
        std::make_unique<TranslatePageActionController>(*tab_interface_);
  }

  void TearDown() override {
    DestroyTab();
    scoped_translate_controller_.reset();
    translate_controller_.reset();
    translate_action_item_ = nullptr;
    browser_actions_.reset();
    actions::ActionManager::GetForTesting().ResetActions();
  }

 protected:
  virtual void SetUpPageActionController() {
    page_action_controller_ = std::make_unique<
        testing::NiceMock<page_actions::MockPageActionController>>();
    scoped_page_action_controller_ = std::make_unique<
        ui::ScopedUnownedUserData<page_actions::PageActionController>>(
        tab_interface_->GetUnownedUserDataHost(), *page_action_controller_);
  }

  void SetTranslateEnabled(bool enabled) {
    ChromeTranslateClient::FromWebContents(web_contents_.get())
        ->GetTranslateManager()
        ->GetLanguageState()
        ->SetTranslateEnabled(enabled);
  }

  void DiscardWebContents() {
    std::unique_ptr<content::WebContents> new_contents =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    ChromeTranslateClient::CreateForWebContents(new_contents.get());

    content::WebContents* old_contents_ptr = web_contents_.get();
    content::WebContents* new_contents_ptr = new_contents.get();
    will_discard_contents_callbacks_.Notify(tab_interface_.get(),
                                            old_contents_ptr, new_contents_ptr);
    ON_CALL(*tab_interface_, GetContents())
        .WillByDefault(Return(new_contents_ptr));
    // Replace and destroy the old `WebContents` (freeing its `LanguageState`),
    // matching `TabModel::DiscardContents()`.
    web_contents_ = std::move(new_contents);
  }

  void DestroyTab() {
    // Destroy in `TabModel` teardown order: `TabFeatures` in reverse
    // declaration order (`TranslatePageActionController`, then
    // `PageActionController`), then `WebContents`, then `TabInterface`.
    controller_.reset();
    scoped_page_action_controller_.reset();
    page_action_controller_.reset();
    web_contents_.reset();
    tab_interface_.reset();
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;

  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface_;
  std::unique_ptr<BrowserActions> browser_actions_;
  std::unique_ptr<testing::NiceMock<MockTranslateController>>
      translate_controller_;
  std::unique_ptr<ui::ScopedUnownedUserData<TranslateController>>
      scoped_translate_controller_;
  raw_ptr<actions::ActionItem> translate_action_item_ = nullptr;

  base::RepeatingCallbackList<
      void(tabs::TabInterface*, content::WebContents*, content::WebContents*)>
      will_discard_contents_callbacks_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<tabs::MockTabInterface> tab_interface_;
  std::unique_ptr<testing::NiceMock<page_actions::MockPageActionController>>
      page_action_controller_;
  std::unique_ptr<ui::ScopedUnownedUserData<page_actions::PageActionController>>
      scoped_page_action_controller_;
  std::unique_ptr<TranslatePageActionController> controller_;
};

class TranslatePageActionControllerRealPageActionTest
    : public TranslatePageActionControllerTest {
 protected:
  void SetUpPageActionController() override {
    ON_CALL(*tab_interface_, IsActivated()).WillByDefault(Return(true));
    real_page_action_controller_ =
        std::make_unique<page_actions::PageActionControllerImpl>(
            *tab_interface_,
            std::vector<actions::ActionId>{kActionShowTranslate},
            properties_provider_, /*pinned_actions_model=*/nullptr,
            /*page_action_model_factory=*/nullptr, &metrics_recorder_factory_);
    action_item_sub_ =
        real_page_action_controller_->CreateActionItemSubscription(
            translate_action_item_);
  }

  void TearDown() override {
    // Destroy `TranslatePageActionController` before `PageActionControllerImpl`
    // to match `TabFeatures` teardown order.
    controller_.reset();
    action_item_sub_ = {};
    real_page_action_controller_.reset();
    TranslatePageActionControllerTest::TearDown();
  }

  page_actions::TestPageActionPropertiesProvider properties_provider_{
      page_actions::PageActionPropertiesMap{
          {kActionShowTranslate,
           page_actions::PageActionProperties{.histogram_name = "Translate"}}}};
  page_actions::NoopPageActionMetricsRecorderFactory metrics_recorder_factory_;
  std::unique_ptr<page_actions::PageActionControllerImpl>
      real_page_action_controller_;
  base::CallbackListSubscription action_item_sub_;
};

TEST_F(TranslatePageActionControllerTest,
       ReturnsEarlyWhenActionCallbackDestroysTab) {
  SetTranslateEnabled(true);
  translate_action_item_->SetEnabled(false);

  EXPECT_CALL(*page_action_controller_, Show(kActionShowTranslate)).Times(0);
  EXPECT_CALL(*translate_controller_, CloseBubble()).Times(0);

  bool destroyed = false;
  base::CallbackListSubscription sub =
      translate_action_item_->AddActionChangedCallback(
          base::BindLambdaForTesting([this, &destroyed]() {
            if (!destroyed) {
              destroyed = true;
              DestroyTab();
            }
          }));

  // Tearing down the tab (controllers, `WebContents`, and `TabInterface`)
  // during `ActionItem::SetEnabled(true)` must return early without
  // dereferencing the freed controller or tab. Invoke
  // `OnTranslateEnabledChanged()` directly so `WebContents` teardown does not
  // run `ContentTranslateDriver::~ContentTranslateDriver()`'s
  // `ObserverList::Clear()` while iterating `translation_observers_`.
  controller_->OnTranslateEnabledChanged(web_contents_.get());
  EXPECT_TRUE(destroyed);
  EXPECT_EQ(controller_, nullptr);
  EXPECT_EQ(tab_interface_, nullptr);
  EXPECT_TRUE(translate_action_item_->GetEnabled());
}

TEST_F(TranslatePageActionControllerTest, ReturnsEarlyWhenHideDestroysTab) {
  bool destroyed = false;
  EXPECT_CALL(*page_action_controller_, Hide(kActionShowTranslate))
      .WillOnce([this, &destroyed]() {
        destroyed = true;
        DestroyTab();
      });
  EXPECT_CALL(*translate_controller_, CloseBubble()).Times(0);

  // Tearing down the tab during `PageActionController::Hide()` must return
  // cleanly without dereferencing `tab_interface_` or calling `CloseBubble()`.
  // Invoke `OnTranslateEnabledChanged()` directly for the same
  // `ObserverList::Clear()` reason noted above.
  controller_->OnTranslateEnabledChanged(web_contents_.get());
  EXPECT_TRUE(destroyed);
  EXPECT_EQ(controller_, nullptr);
  EXPECT_EQ(tab_interface_, nullptr);
}

TEST_F(TranslatePageActionControllerTest,
       DoesNotShowWhenActionCallbackDisablesTranslate) {
  SetTranslateEnabled(true);

  // Reset the action item to disabled so the direct
  // `OnTranslateEnabledChanged()` call below performs a real false->true
  // `SetEnabled()` transition. Calling `OnTranslateEnabledChanged()` directly
  // tests `UpdatePageAction()`'s local re-validation invariant outside
  // `ContentTranslateDriver::translation_observers_`, which enforces
  // `kDisallowReentrancy`.
  translate_action_item_->SetEnabled(false);

  EXPECT_CALL(*page_action_controller_, Show(kActionShowTranslate)).Times(0);
  EXPECT_CALL(*page_action_controller_, Hide(kActionShowTranslate)).Times(1);
  EXPECT_CALL(*translate_controller_, CloseBubble()).Times(1);

  bool callback_ran = false;
  base::CallbackListSubscription sub =
      translate_action_item_->AddActionChangedCallback(
          base::BindLambdaForTesting([this, &callback_ran]() {
            if (!callback_ran) {
              callback_ran = true;
              SetTranslateEnabled(false);
            }
          }));

  controller_->OnTranslateEnabledChanged(web_contents_.get());
  EXPECT_TRUE(callback_ran);
}

TEST_F(TranslatePageActionControllerTest,
       DoesNotCloseBubbleWhenHideReenablesTranslate) {
  bool callback_ran = false;
  EXPECT_CALL(*page_action_controller_, Hide(kActionShowTranslate))
      .WillOnce([this, &callback_ran]() {
        callback_ran = true;
        SetTranslateEnabled(true);
      });
  EXPECT_CALL(*page_action_controller_, Show(kActionShowTranslate)).Times(1);
  EXPECT_CALL(*translate_controller_, CloseBubble()).Times(0);

  // Calling `OnTranslateEnabledChanged()` directly tests `UpdatePageAction()`'s
  // local re-validation invariant outside `ContentTranslateDriver`'s
  // non-reentrant `ObserverList` iteration.
  controller_->OnTranslateEnabledChanged(web_contents_.get());
  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(translate_action_item_->GetEnabled());
}

TEST_F(TranslatePageActionControllerTest,
       DoesNotShowWhenActionCallbackDiscardsWebContents) {
  SetTranslateEnabled(true);
  translate_action_item_->SetEnabled(false);

  EXPECT_CALL(*page_action_controller_, Show(kActionShowTranslate)).Times(0);

  bool callback_ran = false;
  base::CallbackListSubscription sub =
      translate_action_item_->AddActionChangedCallback(
          base::BindLambdaForTesting([this, &callback_ran]() {
            if (!callback_ran) {
              callback_ran = true;
              DiscardWebContents();
            }
          }));

  // Invoke `OnTranslateEnabledChanged()` directly so destroying the discarded
  // `WebContents` does not trigger `ContentTranslateDriver`'s
  // `ObserverList::Clear()` during live iteration.
  controller_->OnTranslateEnabledChanged(web_contents_.get());
  EXPECT_TRUE(callback_ran);
}

TEST_F(TranslatePageActionControllerTest,
       WillDiscardContentsSwitchesTranslationObservationToNewWebContents) {
  DiscardWebContents();

  EXPECT_CALL(*page_action_controller_, Show(kActionShowTranslate)).Times(1);
  SetTranslateEnabled(true);
  EXPECT_TRUE(translate_action_item_->GetEnabled());
}

TEST_F(TranslatePageActionControllerTest,
       ConstructorShowsPageActionWhenTranslateAlreadyEnabled) {
  controller_.reset();
  SetTranslateEnabled(true);
  translate_action_item_->SetEnabled(false);

  EXPECT_CALL(*page_action_controller_, Show(kActionShowTranslate)).Times(1);

  controller_ =
      std::make_unique<TranslatePageActionController>(*tab_interface_);
  EXPECT_TRUE(translate_action_item_->GetEnabled());
}

TEST_F(TranslatePageActionControllerRealPageActionTest,
       PageActionObserverTracksVisibilityAndLogsMetrics) {
  translate::testing::MockTranslateMetricsLogger metrics_logger;
  ChromeTranslateClient::FromWebContents(web_contents_.get())
      ->GetTranslateManager()
      ->RegisterTranslateMetricsLogger(metrics_logger.GetWeakPtr());

  EXPECT_FALSE(translate_action_item_->GetEnabled());
  EXPECT_FALSE(controller_->GetCurrentPageActionState().showing);

  {
    InSequence seq;
    EXPECT_CALL(metrics_logger, LogOmniboxIconChange(true)).Times(1);
    EXPECT_CALL(metrics_logger, LogOmniboxIconChange(false)).Times(1);
  }
  EXPECT_CALL(*translate_controller_, CloseBubble()).Times(1);

  SetTranslateEnabled(true);
  EXPECT_TRUE(translate_action_item_->GetEnabled());
  EXPECT_TRUE(controller_->GetCurrentPageActionState().showing);

  SetTranslateEnabled(false);
  EXPECT_FALSE(controller_->GetCurrentPageActionState().showing);
}

}  // namespace
