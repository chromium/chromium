// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSION_INSTALL_DIALOG_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSION_INSTALL_DIALOG_VIEW_H_

#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "base/timer/elapsed_timer.h"
#include "base/timer/timer.h"
#include "chrome/browser/extensions/extension_install_prompt.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/browser/uninstall_reason.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

class ExpandableSiteListView;
class PictureInPictureInputProtector;
class Profile;
class ExtensionJustificationView;

// Modal dialog that shows when the user attempts to install an extension. Also
// shown if the extension is already installed but needs additional permissions.
// Not a normal "bubble" despite being a subclass of BubbleDialogDelegateView.
class ExtensionInstallDialogView : public views::BubbleDialogDelegateView,
                                   public extensions::ExtensionRegistryObserver,
                                   public views::TextfieldController,
                                   public views::ViewObserver {
  METADATA_HEADER(ExtensionInstallDialogView, views::BubbleDialogDelegateView)

 public:
  // The views::View::id of the ratings section in the dialog.
  static const int kRatingsViewId = 1;
  static const int kMinExtensionRating = 0;
  static const int kMaxExtensionRating = 5;

  ExtensionInstallDialogView(
      std::unique_ptr<ExtensionInstallPromptShowParams> show_params,
      ExtensionInstallPrompt::DoneCallback done_callback,
      std::unique_ptr<extensions::InstallPromptData> prompt);
  ExtensionInstallDialogView(const ExtensionInstallDialogView&) = delete;
  ExtensionInstallDialogView& operator=(const ExtensionInstallDialogView&) =
      delete;
  ~ExtensionInstallDialogView() override;

  // Returns the interior ScrollView of the dialog. This allows us to inspect
  // the contents of the DialogView.
  const views::ScrollView* scroll_view() const { return scroll_view_; }

  static void SetInstallButtonDelayForTesting(int timeout_in_ms);

  // views::BubbleDialogDelegateView:
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void AddedToWidget() override;
  bool IsDialogButtonEnabled(ui::mojom::DialogButton button) const override;
  std::u16string GetAccessibleWindowTitle() const override;
  bool ShouldIgnoreButtonPressedEventHandling(
      View* button,
      const ui::Event& event) const override;
  bool ShouldAllowKeyEventsDuringInputProtection() const override;

  ExtensionInstallPromptShowParams* GetShowParamsForTesting();
  void ClickLinkForTesting();
  bool IsJustificationFieldVisibleForTesting();
  void SetJustificationTextForTesting(const std::u16string& new_text);
  bool ShouldIgnoreButtonPressedEventHandlingForTesting(
      View* button,
      const ui::Event& event) const;
  bool ShouldAllowKeyEventsDuringInputProtectionForTesting() const;
  views::RadioButton* on_click_radio_button_for_testing() {
    return on_click_radio_button_;
  }
  views::RadioButton* always_on_sites_radio_button_for_testing() {
    return always_on_sites_radio_button_;
  }
  ExpandableSiteListView* site_list_view_for_testing() {
    return site_list_view_;
  }

 private:
  void CloseDialog();

  // extensions::ExtensionRegistryObserver:
  void OnExtensionUninstalled(content::BrowserContext* browser_context,
                              const extensions::Extension* extension,
                              extensions::UninstallReason reason) override;
  void OnShutdown(extensions::ExtensionRegistry* registry) override;

  void LinkClicked();
  void OnDialogCanceled();
  void OnDialogAccepted();

  // Creates the contents area that contains permissions and other extension
  // info.
  void CreateContents();

  // Returns the title container, which contains the title and (maybe) webstore
  // data.
  [[nodiscard]] std::unique_ptr<views::TableLayoutView> CreateTitleContainer();

  // Returns the webstore data builder, which contains information about the
  // extension on the webstore.
  [[nodiscard]] views::Builder<views::BoxLayoutView>
  CreateWebstoreDataBuilder();

  // Returns the extension info container, which contains extension permissions,
  // justification views, and/or site access options.
  [[nodiscard]] std::unique_ptr<views::ScrollView> CreateExtensionInfoContainer(
      bool has_permissions,
      bool requires_justification,
      bool has_site_access_options);

  // Caps `scroll_view_` maximum height so that the dialog fits within the
  // display work area, clamped between
  // `DISTANCE_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT` and
  // `DISTANCE_MODAL_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT`.
  void UpdateScrollViewMaxHeight();

  // Creates the site access radio group section shown at the top of "It can:".
  [[nodiscard]] std::unique_ptr<views::View> CreateSiteAccessSection();
  void UpdateAlwaysOnSitesAccessibleDescription();

  // views::TextfieldController:
  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override;

  // views::ViewObserver:
  void OnViewAddedToWidget(views::View* observed_view) override;
  void OnViewPreferredSizeChanged(views::View* observed_view) override;
  void OnViewIsDeleting(views::View* observed_view) override;

  // Enables the install button and updates the dialog buttons.
  void EnableInstallButton();

  raw_ptr<Profile> profile_;
  std::unique_ptr<ExtensionInstallPromptShowParams> show_params_;
  ExtensionInstallPrompt::DoneCallback done_callback_;
  std::unique_ptr<extensions::InstallPromptData> prompt_;
  base::ScopedObservation<extensions::ExtensionRegistry,
                          extensions::ExtensionRegistryObserver>
      extension_registry_observation_{this};

  // The scroll view containing all the details for the dialog (including all
  // collapsible/expandable sections).
  raw_ptr<views::ScrollView> scroll_view_;

  // Used to record time between dialog creation and acceptance, cancellation,
  // or dismissal.
  std::optional<base::ElapsedTimer> install_result_timer_;

  // Used to delay the activation of the install button.
  base::OneShotTimer enable_install_timer_;

  // Used to determine whether the install button should be enabled.
  bool install_button_enabled_;

  // Along with install_button_enabled_, used to determine whether the extension
  // request button should be enabled. Its value is initialized to |true| so
  // that it has no effect unless the justification field is present and the
  // entered text length is larger than the defined limit.
  bool request_button_enabled_ = true;

  // Radio buttons and site list used to select site access permissions on
  // install.
  raw_ptr<views::RadioButton> on_click_radio_button_ = nullptr;
  raw_ptr<views::RadioButton> always_on_sites_radio_button_ = nullptr;
  raw_ptr<ExpandableSiteListView> site_list_view_ = nullptr;

  // The justification text field view where users enter their justification for
  // requesting an extension.
  raw_ptr<ExtensionJustificationView> justification_view_ = nullptr;

  // The PictureInPictureInputProtector tracks dialog occlusions by
  // Picture-in-Picture windows, to ensure input protection and ignore spurious
  // interactions.
  std::unique_ptr<PictureInPictureInputProtector>
      picture_in_picture_input_protector_;

  base::ScopedMultiSourceObservation<views::View, views::ViewObserver>
      preferred_size_observations_{this};
  base::ScopedObservation<views::View, views::ViewObserver>
      dialog_client_view_observation_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_EXTENSIONS_EXTENSION_INSTALL_DIALOG_VIEW_H_
