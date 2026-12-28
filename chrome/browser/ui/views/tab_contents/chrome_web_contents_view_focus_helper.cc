// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tab_contents/chrome_web_contents_view_focus_helper.h"

#include "base/memory/ptr_util.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/location_bar/location_bar_override_data.h"
#include "chrome/browser/ui/sad_tab_controller.h"
#include "chrome/browser/ui/sad_tab_helper.h"
#include "chrome/browser/ui/tabs/public/tab_dialog_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace {

bool IsInWebUIToolbar(views::View* view_to_check) {
  for (views::View* v = view_to_check; v; v = v->parent()) {
    if (v->GetProperty(views::kElementIdentifierKey) ==
        kWebUIToolbarElementIdentifier) {
      return true;
    }
  }
  return false;
}

}  // namespace

ChromeWebContentsViewFocusHelper::ChromeWebContentsViewFocusHelper(
    content::WebContents* web_contents)
    : content::WebContentsUserData<ChromeWebContentsViewFocusHelper>(
          *web_contents) {}

ChromeWebContentsViewFocusHelper::~ChromeWebContentsViewFocusHelper() = default;

bool ChromeWebContentsViewFocusHelper::Focus() {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(&GetWebContents());
  SadTabHelper* sad_tab_helper = tab ? SadTabHelper::From(tab) : nullptr;
  if (sad_tab_helper) {
    SadTabController* sad_tab =
        static_cast<SadTabController*>(sad_tab_helper->sad_tab());
    if (sad_tab) {
      sad_tab->RequestFocus();
      return true;
    }
  }

  // Don't forward the focus to the modal dialog during the focus restoration.
  // Otherwise, the browser window could fail to activate. See
  // TabDialogManagerDesktopWidgetUiTest.ActivateBrowserWindowWhenModalIsActive.
  if (GetFocusManager() && GetFocusManager()->IsSettingFocusedView() &&
      GetFocusManager()->focus_change_reason() ==
          views::FocusManager::FocusChangeReason::kFocusRestore) {
    return false;
  }

  const web_modal::WebContentsModalDialogManager* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(
          &GetWebContents());
  if (manager && manager->IsDialogActive()) {
    manager->FocusTopmostDialog();
    return true;
  }

  tabs::TabInterface* tab_interface =
      tabs::TabInterface::MaybeGetFromContents(&GetWebContents());
  // WebApps and unit tests don't have TabFeatures and TabDialogManager.
  tabs::TabDialogManager* tab_dialog_manager =
      tabs::TabDialogManager::From(tab_interface);
  if (tab_dialog_manager && tab_dialog_manager->MaybeActivateDialog()) {
    return true;
  }

  return false;
}

bool ChromeWebContentsViewFocusHelper::TakeFocus(bool reverse) {
  views::FocusManager* focus_manager = GetFocusManager();
  if (focus_manager) {
    focus_manager->AdvanceFocus(reverse);
    return true;
  }
  return false;
}

void ChromeWebContentsViewFocusHelper::StoreFocus() {
  last_focused_view_tracker_.SetView(nullptr);
  if (!GetFocusManager()) {
    return;
  }

  views::View* focused_view = GetFocusManager()->GetFocusedView();
  if (!focused_view) {
    return;
  }

  // Most things on the toolbar are FocusBehavior::ACCESSIBLE_ONLY, and don't
  // get focus restored to them on tab switch. When the WebUI toolbar is in use,
  // those get lumped with things that should get focus, like the location bar,
  // resulting in undesired restoration (see crbug.com/508632926). So save
  // webui-toolbar focus only if something in the location bar is focused.
  // This will get WebView focus restored uniformly, and
  // WebUIReadOnlyOmnibox::OnTabChanged will take care of element focus.
  if (IsInWebUIToolbar(focused_view)) {
    auto* location_bar =
        location_bar::GetLocationBarForWebContents(&GetWebContents());
    if (!location_bar || !location_bar->IsFocusWithin()) {
      return;
    }
  }
  last_focused_view_tracker_.SetView(focused_view);
}

bool ChromeWebContentsViewFocusHelper::RestoreFocus() {
  views::View* view_to_focus = GetStoredFocus();
  if (!view_to_focus) {
    last_focused_view_tracker_.SetView(nullptr);
    return false;
  }

  // Only clear the view once it has focus. If the browser window is inactive,
  // `RequestFocus()` only requests activation, and `BrowserView` calls
  // `RestoreFocus()` again once the window is active.
  view_to_focus->RequestFocus();
  views::View* stored_view = last_focused_view_tracker_.view();
  views::FocusManager* focus_manager = GetFocusManager();
  if (stored_view && focus_manager &&
      stored_view->Contains(focus_manager->GetFocusedView())) {
    last_focused_view_tracker_.SetView(nullptr);
  }
  return true;
}

void ChromeWebContentsViewFocusHelper::ResetStoredFocus() {
  last_focused_view_tracker_.SetView(nullptr);
}

void ChromeWebContentsViewFocusHelper::ResetStoredFocusIfMatching(
    const views::View* view) {
  if (view && last_focused_view_tracker_.view() == view) {
    last_focused_view_tracker_.SetView(nullptr);
  }
}

views::View* ChromeWebContentsViewFocusHelper::GetStoredFocus() {
  views::View* last_focused_view = last_focused_view_tracker_.view();
  views::FocusManager* focus_manager = GetFocusManager();
  if (last_focused_view && focus_manager && last_focused_view->IsFocusable() &&
      focus_manager->ContainsView(last_focused_view)) {
    return last_focused_view;
  }
  return nullptr;
}

void ChromeWebContentsViewFocusHelper::SetStoredFocusView(views::View* view) {
  last_focused_view_tracker_.SetView(view);
}

gfx::NativeView ChromeWebContentsViewFocusHelper::GetActiveNativeView() {
  return GetWebContents().GetNativeView();
}

views::Widget* ChromeWebContentsViewFocusHelper::GetTopLevelWidget() {
  return views::Widget::GetTopLevelWidgetForNativeView(GetActiveNativeView());
}

views::FocusManager* ChromeWebContentsViewFocusHelper::GetFocusManager() {
  views::Widget* toplevel_widget = GetTopLevelWidget();
  return toplevel_widget ? toplevel_widget->GetFocusManager() : nullptr;
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(ChromeWebContentsViewFocusHelper);
