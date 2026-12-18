// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_tab_close_skip_beforeunload_user_data.h"
#include "chrome/browser/actor/ui/actor_task_unload_handler.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager_interface.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/test_support/glic_browser_interactive_test.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"
#include "chrome/browser/ui/unload_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/test/dialog_test.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace {

views::Widget* GetActorDialogWidget(UnloadController* controller) {
  if (!controller) {
    return nullptr;
  }
  for (const auto& h : controller->tab_unload_handlers_for_testing()) {
    if (auto* handler = static_cast<actor::ActorTaskUnloadHandler*>(h.get())) {
      if (auto* widget = handler->GetActiveDialogWidgetForTesting()) {
        return widget;
      }
    }
  }
  return nullptr;
}

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kActiveTabId);

// TODO(crbug.com/537847367): Migrate this test suite to GlicBrowserTest.
class UnloadControllerGlicInteractiveUiTest
    : public glic::GlicBrowserInteractiveTest {
 public:
  UnloadControllerGlicInteractiveUiTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlicConfirmTabClose, features::kGlic, features::kGlicActor,
         features::kGlicActorUi},
        {});
  }

 protected:
  void SetGlicAccessing(bool accessing) {
    if (accessing) {
      if (auto* unload_controller = UnloadController::From(GetBrowser())) {
        if (!unload_controller->HasTabUnloadHandlers()) {
          unload_controller->AddTabUnloadHandler(
              std::make_unique<::actor::ActorTaskUnloadHandler>());
        }
      }
    }
    ::actor::ActorTaskTabCloseConfirmDialog::SetShowAlwaysReturnsTrueForTesting(
        accessing);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class UnloadControllerGlicDisabledInteractiveUiTest
    : public glic::GlicBrowserInteractiveTest {
 public:
  UnloadControllerGlicDisabledInteractiveUiTest() {
    scoped_feature_list_.InitWithFeatures({features::kGlic},
                                          {features::kGlicConfirmTabClose});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(UnloadControllerGlicInteractiveUiTest,
                       DialogAppearsWhenActive) {
  RunTestSequence(
      InstrumentTab(kActiveTabId), SelectTab(kTabStripElementId, 0),
      Do([&]() { SetGlicAccessing(true); }), Do([&]() {
        content::WebContents* web_contents =
            GetTabListInterface()->GetTab(0)->GetContents();
        BrowserWebContentsDelegate::From(GetBrowser())
            ->CloseContents(web_contents);
      }),
      InAnyContext(WaitForShow(actor::ActorTaskTabCloseConfirmDialog::kViewId)),
      Check([&]() {
        auto* dialog =
            GetActorDialogWidget(UnloadController::From(GetBrowser()));
        if (!dialog) {
          return false;
        }
        SetGlicAccessing(false);
        dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
        return true;
      }),
      // Cleanup so teardown closes the window normally
      Do([&]() { SetGlicAccessing(false); }));
}

IN_PROC_BROWSER_TEST_F(UnloadControllerGlicInteractiveUiTest, EndToEndLogTest) {
  RunTestSequence(
      InstrumentTab(kActiveTabId), SelectTab(kTabStripElementId, 0), Do([&]() {
        SetGlicAccessing(true);

        // This simulates closing the active tab via CloseContents.
        content::WebContents* web_contents =
            GetTabListInterface()->GetTab(0)->GetContents();
        BrowserWebContentsDelegate::From(GetBrowser())
            ->CloseContents(web_contents);
      }),
      InAnyContext(WaitForShow(actor::ActorTaskTabCloseConfirmDialog::kViewId)),
      Check([&]() {
        auto* dialog =
            GetActorDialogWidget(UnloadController::From(GetBrowser()));
        if (!dialog) {
          return false;
        }
        SetGlicAccessing(false);
        dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
        return true;
      }),
      Do([&]() { SetGlicAccessing(false); }));
}

IN_PROC_BROWSER_TEST_F(UnloadControllerGlicInteractiveUiTest,
                       WindowCloseCancelWithBrowserCloseManager) {
  RunTestSequence(
      InstrumentTab(kActiveTabId), SelectTab(kTabStripElementId, 0), Do([&]() {
        SetGlicAccessing(true);
        chrome::CloseAllBrowsersAndQuit();
      }),
      InAnyContext(WaitForShow(actor::ActorTaskTabCloseConfirmDialog::kViewId)),
      Check([&]() {
        auto* dialog =
            GetActorDialogWidget(UnloadController::From(GetBrowser()));
        if (!dialog) {
          return false;
        }
        EXPECT_EQ(dialog->widget_delegate()->GetModalType(),
                  ui::mojom::ModalType::kChild);
        SetGlicAccessing(false);
        dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
        return !UnloadController::From(GetBrowser())
                    ->is_attempting_to_close_browser();
      }),
      Check([&]() {
        return !browser_shutdown::IsTryingToQuit() &&
               GetTabListInterface()->GetTabCount() > 0;
      }),
      Do([&]() { SetGlicAccessing(false); }));
}

IN_PROC_BROWSER_TEST_F(UnloadControllerGlicInteractiveUiTest,
                       WindowCloseConfirmAndDrainTabsWithBrowserCloseManager) {
  ui_test_utils::BrowserDestroyedObserver observer(GetBrowser());

  RunTestSequence(
      InstrumentTab(kActiveTabId), SelectTab(kTabStripElementId, 0), Do([&]() {
        SetGlicAccessing(true);
        chrome::CloseAllBrowsersAndQuit();
      }),
      InAnyContext(WaitForShow(actor::ActorTaskTabCloseConfirmDialog::kViewId)),
      Check([&]() {
        auto* dialog =
            GetActorDialogWidget(UnloadController::From(GetBrowser()));
        if (!dialog) {
          return false;
        }
        SetGlicAccessing(false);
        dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
        return true;
      }),
      WaitForHide(actor::ActorTaskTabCloseConfirmDialog::kViewId));

  observer.Wait();
  EXPECT_TRUE(browser_shutdown::IsTryingToQuit());
}

IN_PROC_BROWSER_TEST_F(UnloadControllerGlicInteractiveUiTest,
                       SingleTabDialogFollowedByQuitCancel) {
  views::Widget* original_dialog = nullptr;
  RunTestSequence(
      InstrumentTab(kActiveTabId), SelectTab(kTabStripElementId, 0), Do([&]() {
        SetGlicAccessing(true);
        content::WebContents* web_contents =
            GetTabListInterface()->GetTab(0)->GetContents();
        BrowserWebContentsDelegate::From(GetBrowser())
            ->CloseContents(web_contents);
      }),
      InAnyContext(WaitForShow(actor::ActorTaskTabCloseConfirmDialog::kViewId)),
      Check([&]() {
        original_dialog =
            GetActorDialogWidget(UnloadController::From(GetBrowser()));
        if (!original_dialog) {
          return false;
        }
        chrome::CloseAllBrowsersAndQuit();
        return browser_shutdown::IsTryingToQuit() &&
               UnloadController::From(GetBrowser())
                   ->is_attempting_to_close_browser() &&
               GetActorDialogWidget(UnloadController::From(GetBrowser())) ==
                   original_dialog;
      }),
      Check([&]() {
        SetGlicAccessing(false);
        original_dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
        return !UnloadController::From(GetBrowser())
                    ->is_attempting_to_close_browser();
      }),
      Check([&]() {
        return !browser_shutdown::IsTryingToQuit() &&
               GetTabListInterface()->GetTabCount() > 0;
      }),
      Do([&]() { SetGlicAccessing(false); }));
}

IN_PROC_BROWSER_TEST_F(UnloadControllerGlicInteractiveUiTest,
                       SingleTabDialogFollowedByQuitAccept) {
  ui_test_utils::BrowserDestroyedObserver observer(GetBrowser());
  views::Widget* original_dialog = nullptr;

  RunTestSequence(
      InstrumentTab(kActiveTabId), SelectTab(kTabStripElementId, 0), Do([&]() {
        SetGlicAccessing(true);
        content::WebContents* web_contents =
            GetTabListInterface()->GetTab(0)->GetContents();
        BrowserWebContentsDelegate::From(GetBrowser())
            ->CloseContents(web_contents);
      }),
      InAnyContext(WaitForShow(actor::ActorTaskTabCloseConfirmDialog::kViewId)),
      Check([&]() {
        original_dialog =
            GetActorDialogWidget(UnloadController::From(GetBrowser()));
        if (!original_dialog) {
          return false;
        }
        chrome::CloseAllBrowsersAndQuit();
        return browser_shutdown::IsTryingToQuit() &&
               UnloadController::From(GetBrowser())
                   ->is_attempting_to_close_browser() &&
               GetActorDialogWidget(UnloadController::From(GetBrowser())) ==
                   original_dialog;
      }),
      Check([&]() {
        SetGlicAccessing(false);
        original_dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
        return true;
      }),
      WaitForHide(actor::ActorTaskTabCloseConfirmDialog::kViewId));

  observer.Wait();
  EXPECT_TRUE(browser_shutdown::IsTryingToQuit());
}

IN_PROC_BROWSER_TEST_F(UnloadControllerGlicInteractiveUiTest,
                       InactiveTabActivationOnClose) {
  ASSERT_TRUE(AddTabAtIndex(1, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  GetTabListInterface()->ActivateTab(
      GetTabListInterface()->GetTab(0)->GetHandle());
  ASSERT_EQ(0, GetTabListInterface()->GetActiveIndex());

  SetGlicAccessing(true);
  base::ScopedClosureRunner cleanup(
      base::BindLambdaForTesting([&]() { SetGlicAccessing(false); }));

  content::WebContents* bg_contents =
      GetTabListInterface()->GetTab(1)->GetContents();
  BrowserWebContentsDelegate::From(GetBrowser())->CloseContents(bg_contents);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GetTabListInterface()->GetActiveIndex() == 1; }));

  views::Widget* dialog =
      GetActorDialogWidget(UnloadController::From(GetBrowser()));
  ASSERT_TRUE(dialog);
  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
}

// A dialog opened by a single-tab close can outlive the tab's need for
// confirmation. Cancelling it after the window close is committed must not
// reset the close.
IN_PROC_BROWSER_TEST_F(UnloadControllerGlicInteractiveUiTest,
                       StaleDialogCancelAfterWindowCloseCommitted) {
  NavigateTab(*GetTabListInterface()->GetActiveTab(), GURL("about:blank"));
  UnloadController* controller = UnloadController::From(GetBrowser());
  SetGlicAccessing(true);
  base::ScopedClosureRunner cleanup(
      base::BindLambdaForTesting([&]() { SetGlicAccessing(false); }));

  BrowserWebContentsDelegate::From(GetBrowser())
      ->CloseContents(GetTabListInterface()->GetTab(0)->GetContents());
  views::Widget* dialog = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    dialog = GetActorDialogWidget(controller);
    return dialog != nullptr;
  }));

  // The tab no longer needs confirmation, so the window X path commits the
  // close while the dialog is still open.
  cleanup.RunAndReset();
  ASSERT_TRUE(controller->HandleBeforeClose());

  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
  EXPECT_TRUE(controller->is_attempting_to_close_browser());
}

// Tests that if the flag is disabled, the dialog does not appear.
IN_PROC_BROWSER_TEST_F(UnloadControllerGlicDisabledInteractiveUiTest,
                       NoDialogWhenFlagDisabled) {
  ASSERT_TRUE(AddTabAtIndex(0, GURL("about:blank"), ui::PAGE_TRANSITION_TYPED));
  content::WebContents* web_contents =
      GetTabListInterface()->GetTab(0)->GetContents();

  glic::GlicKeyedService* service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(GetProfile());
  ASSERT_TRUE(service);
  service->SetContextAccessIndicator(true);

  // Should be allowed to close immediately without dialog.
  EXPECT_FALSE(UnloadController::From(GetBrowser())
                   ->RunUnloadListenerBeforeClosing(web_contents));
}

}  // namespace
