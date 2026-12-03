// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_VIEW_H_

#include <memory>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "chrome/browser/ui/views/extensions/extensions_menu_dismissal_tracker.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/browser/permissions/site_permissions_helper.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/label_button.h"

namespace content {
class WebContents;
}  // namespace content

namespace views {
class Button;
class View;
}  // namespace views

class BrowserWindowInterface;
class ExtensionsContainerViews;
class ExtensionMenuItemView;

// This bubble view displays a list of user extensions and a button to get to
// managing the user's extensions (chrome://extensions).
class ExtensionsMenuView : public views::BubbleDialogDelegateView,
                           public ToolbarActionsModel::Observer {
  METADATA_HEADER(ExtensionsMenuView, views::BubbleDialogDelegateView)

 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kBackButtonElementId);

  // If `on_back_button_clicked` is non-null, renders a back button in the
  // bubble title view that closes the bubble widget before invoking it.
  ExtensionsMenuView(views::BubbleAnchor anchor,
                     BrowserWindowInterface* browser,
                     ExtensionsContainer* extensions_container,
                     ExtensionsContainerViews* extensions_container_views,
                     base::RepeatingClosure on_back_button_clicked = {});
  ExtensionsMenuView(const ExtensionsMenuView&) = delete;
  ExtensionsMenuView& operator=(const ExtensionsMenuView&) = delete;
  ~ExtensionsMenuView() override;

  // Displays the ExtensionsMenu with |anchor|, attached to |browser|, and
  // with the associated |extensions_container|.
  // If `on_back_button_clicked` is non-null, renders a back button in the
  // bubble title view that closes the bubble widget before invoking it.
  // Only one menu is allowed to be shown at a time (outside of tests).
  static views::Widget* ShowBubble(
      views::BubbleAnchor anchor,
      BrowserWindowInterface* browser,
      ExtensionsContainer* extensions_container,
      ExtensionsContainerViews* extensions_container_views,
      base::RepeatingClosure on_back_button_clicked = {});

  // Returns true if there is currently an ExtensionsMenuView showing (across
  // all browsers and profiles).
  static bool IsShowing();

  // Hides the currently-showing ExtensionsMenuView, if any exists.
  static void Hide();

  // Returns the currently-showing ExtensionsMenuView, if any exists.
  static ExtensionsMenuView* GetExtensionsMenuViewForTesting();

  // Returns the children of a section for the given `site_interaction`.
  static std::vector<ExtensionMenuItemView*> GetSortedItemsForSectionForTesting(
      extensions::SitePermissionsHelper::SiteInteraction site_interaction);

  // views::BubbleDialogDelegateView:
  void AddedToWidget() override;
  std::u16string GetAccessibleWindowTitle() const override;

  // ToolbarActionsModel::Observer:
  void OnToolbarActionAdded(const ToolbarActionsModel::ActionId& item) override;
  void OnToolbarActionRemoved(
      const ToolbarActionsModel::ActionId& action_id) override;
  void OnToolbarActionUpdated(
      const ToolbarActionsModel::ActionId& action_id) override;
  void OnToolbarModelInitialized() override;
  void OnToolbarPinnedActionsChanged() override;

  // For testing.
  base::flat_set<raw_ptr<ExtensionMenuItemView, DanglingUntriaged>>
  extensions_menu_items_for_testing();
  views::Button* manage_extensions_button_for_testing();
  // Returns a scoped object allowing test dialogs to be created (i.e.,
  // instances of the ExtensionsMenuView that are not created through
  // ShowBubble()).
  // We don't just use ShowBubble() in tests because a) there can be more than
  // one instance of the menu, and b) the menu, when shown, is dismissed by
  // changes in focus, which isn't always desirable. Additionally, constructing
  // the view directly is more friendly to unit test setups.
  static base::AutoReset<bool> AllowInstancesForTesting();

 private:
  // A "section" within the menu, based on the extension's current access to
  // the page.
  struct Section {
    // The root view for this section; this is used to toggle the visibility of
    // the entire section (depending on whether there are any menu items).
    raw_ptr<views::View> container;

    // The view containing only the extension menu items for this section. This
    // is separated for easy sorting, insertion, and iteration of menu items.
    // The children are guaranteed to only be ExtensionMenuItemViews.
    raw_ptr<views::View> menu_items;

    // The id of the string to use for the section heading.
    const int header_string_id;

    // The id of the string to use for the longer description of the section.
    const int description_string_id;

    // The site interaction that this section is handling.
    const extensions::SitePermissionsHelper::SiteInteraction site_interaction;
  };

  // Initially populates the menu by creating sections with menu items for all
  // extensions.
  void Populate();

  std::unique_ptr<views::View> CreateExtensionButtonsContainer();

  // Returns the appropriate section for the given `site_interaction`.
  Section* GetSectionForSiteInteraction(
      extensions::SitePermissionsHelper::SiteInteraction site_interaction);

  // Sorts the views within all sections by the name of the action.
  void SortMenuItemsByName();

  // Inserts the menu item into the appropriate section (but not necessarily at
  // the right spot).
  void InsertMenuItem(ExtensionMenuItemView* menu_item);

  // Adds a menu item for a newly-added extension.
  void CreateAndInsertNewItem(const ToolbarActionsModel::ActionId& id);

  // Updates the visibility of the menu sections. A given section should be
  // visible if there are any extensions displayed in it.
  void UpdateSectionVisibility();

  // Updates the menu.
  void Update();

  // Handles active tab changes on `browser`.
  void OnActiveTabChanged(BrowserWindowInterface* browser);

  // Updates the subscription to the active tab's TabUIHelper.
  void UpdateActiveTabSubscription(tabs::TabInterface* tab);

  // Runs a set of sanity checks on the appearance of the menu. This is a no-op
  // if DCHECKs are disabled.
  void SanityCheck();

  content::WebContents* GetActiveWebContents() const;

  const raw_ptr<BrowserWindowInterface> browser_;
  ExtensionsMenuDismissalTracker dismissal_tracker_;
  const raw_ref<ExtensionsContainer> extensions_container_;
  const raw_ptr<ExtensionsContainerViews> extensions_container_views_;
  const raw_ptr<ToolbarActionsModel> toolbar_model_;
  base::ScopedObservation<ToolbarActionsModel, ToolbarActionsModel::Observer>
      toolbar_model_observation_{this};
  base::CallbackListSubscription active_tab_subscription_;
  base::CallbackListSubscription active_tab_ui_subscription_;
  base::RepeatingClosure on_back_button_clicked_;

  // A collection of all menu item views in the menu. Note that this is
  // *unordered*, since the menu puts extensions into different sections.
  base::flat_set<raw_ptr<ExtensionMenuItemView, DanglingUntriaged>>
      extensions_menu_items_;

  raw_ptr<views::LabelButton> manage_extensions_button_ = nullptr;

  // The different sections in the menu.
  Section cant_access_;
  Section wants_access_;
  Section has_access_;

  base::WeakPtrFactory<ExtensionsMenuView> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSIONS_MENU_VIEW_H_
