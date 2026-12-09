// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PROFILES_PROFILE_MENU_VIEW_BASE_H_
#define CHROME_BROWSER_UI_VIEWS_PROFILES_PROFILE_MENU_VIEW_BASE_H_

#include <stddef.h>

#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/views/close_bubble_on_tab_activation_helper.h"
#include "chrome/browser/ui/views/controls/hover_button.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/user_education/common/new_badge/new_badge_controller.h"
#include "content/public/browser/web_contents_delegate.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/style/typography.h"
#include "ui/views/view_tracker.h"

class BrowserWindowInterface;
class ProfileAttributesEntry;

namespace views {
class Button;
}  // namespace views

namespace ui {
class ColorProvider;
}  // namespace ui

// This class provides the UI for different menus that are created by user
// clicking the avatar button.
class ProfileMenuViewBase : public content::WebContentsDelegate,
                            public views::BubbleDialogDelegateView {
  METADATA_HEADER(ProfileMenuViewBase, views::BubbleDialogDelegateView)

 public:
  // Enumeration of all actionable items in the profile menu.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(ActionableItem)
  enum class ActionableItem {
    kManageGoogleAccountButton = 0,
    // DEPRECATED: kPasswordsButton = 1,
    // DEPRECATED: kCreditCardsButton = 2,
    // DEPRECATED: kAddressesButton = 3,
    kGuestProfileButton = 4,
    kManageProfilesButton = 5,
    // DEPRECATED: kLockButton = 6,
    kExitProfileButton = 7,
    kSyncErrorButton = 8,
    // DEPRECATED: kCurrentProfileCard = 9,
    // Note: kSigninButton and kSigninAccountButton should probably be renamed
    // to kSigninAndEnableSyncButton and kEnableSyncForSignedInAccountButton.
    kSigninButton = 10,
    kSigninAccountButton = 11,
    kSignoutButton = 12,
    kOtherProfileButton = 13,
    // DEPRECATED: kCookiesClearedOnExitLink = 14,
    kAddNewProfileButton = 15,
    kSyncSettingsButton = 16,
    kEditProfileButton = 17,
    // DEPRECATED: kCreateIncognitoShortcutButton = 18,
    kEnableSyncForWebOnlyAccountButton = 19,
    kProfileManagementLabel = 20,
    kSigninReauthButton = 21,
    kAutofillSettingsButton = 22,
    // DEPRECATED: kHistorySyncOptInButton = 23,
    kBatchUploadButton = 24,
    kAccountSettingsButton = 25,
    kGoogleServicesSettingsButton = 26,
    kHistorySyncButton = 27,
    kBatchUploadWithBookmarksAsPrimaryButton = 28,
    kBatchUploadAsPrimaryButton = 29,
    kBatchUploadWindows10DepreciationAsPrimaryButton = 30,
    kPasskeyUnlockButton = 31,
    kSigninOnPhoneButton = 32,
    kSwitchAccountButton = 33,

    kMaxValue = kSwitchAccountButton,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/profile/enums.xml:ProfileMenuActionableItem)

  enum class AvatarRingType { kNone, kDotted, kGradient };

  // Parameters for `SetProfileIdentityWithCallToAction()`
  struct IdentitySectionParams {
    IdentitySectionParams();
    ~IdentitySectionParams();

    IdentitySectionParams(const IdentitySectionParams&) = delete;
    IdentitySectionParams& operator=(const IdentitySectionParams&) = delete;

    IdentitySectionParams(IdentitySectionParams&&);
    IdentitySectionParams& operator=(IdentitySectionParams&&);

    // Optional header displayed at the top (e.g. for management notice).
    // `header_string` and `header_image` must both be non-empty for the header
    // to be shown.
    std::u16string header_string;
    ui::ImageModel header_image;
    base::RepeatingClosure header_action;

    // `profile_image` must not be empty. It does not need to be circular.
    ui::ImageModel profile_image;
    AvatarRingType avatar_ring = AvatarRingType::kNone;
    // This padding does not make the avatar larger in the menu.
    // `profile_image` is drawn smaller to leave space around for the padding.
    int profile_image_padding = 0;
    std::u16string badge_label;

    // Must not be empty.
    std::u16string title;

    // Only shown if not empty (see disclaimer below).
    std::u16string email_subtitle;
    std::u16string subtitle;

    // If `button_text` is empty, no button is shown.
    // Disclaimer: This function does not support showing a button with no
    // subtitle. If the `subtitle` or `email_subtitle` are empty then
    // `button_text` must be empty.
    std::u16string button_text;

    // If `button_image` is empty, the button has no image.
    ui::ImageModel button_image;

    // Must be valid if there is a button.
    base::RepeatingClosure button_action;
  };

  // Size of the large identity image in the Sync info section (deprecated).
  static constexpr int kIdentityImageSize = 64;
  // Size of the large identity image in the identity info section.
  static constexpr int kIdentityInfoImageSize = 56;
  // Size of the badge shown with the identity image when the profile is
  // managed. This can be the business icon or a logo set by the
  // `EnterpriseLogoUrl` policy.
  static constexpr int kManagementBadgeSize = 24;
  // Size of the small identity image shown inside the signin button.
  static constexpr int kIdentityImageSizeForButton = 22;
  // Size of the profile image in the "Other profiles" section, matches the
  // icon size of other rows.
  static constexpr int kOtherProfileImageSize = 16;

  // `browser` must not be nullptr.
  ProfileMenuViewBase(views::BubbleAnchor anchor_element,
                      BrowserWindowInterface* browser);
  ~ProfileMenuViewBase() override;

  ProfileMenuViewBase(const ProfileMenuViewBase&) = delete;
  ProfileMenuViewBase& operator=(const ProfileMenuViewBase&) = delete;

  // Returns a formatted profile display name based on the name form in `entry`.
  static std::u16string GetProfileIdentifier(
      const ProfileAttributesEntry& entry);

  // Resizes and crops `image_model` to a circular shape.
  // Note: if the image is backed by a vector icon, it is actually not cropped.
  // Cropping it would require theme colors which are not necessarily available,
  // and it is best to avoid cropping icons anyway -- icons naturally fitting in
  // the circle should be used instead.
  static ui::ImageModel GetCircularSizedImage(const ui::ImageModel& image_model,
                                              int size);

  // This method is called once to add all menu items.
  virtual void BuildMenu() = 0;

  // See `IdentitySectionParams` for documentation of the parameters.
  void SetProfileIdentityWithCallToAction(IdentitySectionParams params);

  void AddFeatureButton(const std::u16string& text,
                        base::RepeatingClosure action,
                        const gfx::VectorIcon& icon,
                        float icon_to_image_ratio = 1.0f,
                        user_education::DisplayNewBadge display_new_badge = {});
  void SetProfileManagementHeading(const std::u16string& heading);

  // Does not resize the image.
  void AddAvailableProfile(
      const ui::ImageModel& image_model,
      const std::u16string& name,
      bool is_guest,
      views::Button::PressedCallback::Callback action,
      const std::u16string& extra_accessible_text = std::u16string());

  void AddProfileManagementFeaturesSeparator();
  void AddProfileManagementFeatureButton(const gfx::VectorIcon& icon,
                                         const std::u16string& text,
                                         base::RepeatingClosure action);
  void AddProfileManagementFeatureButton(
      const gfx::VectorIcon& icon,
      const std::u16string& text,
      views::Button::PressedCallback::Callback action);

  void AddBottomMargin();

  // Records an explicit user click on an actionable item.
  // Must be called inside each button/link action, which also helps
  // `ProfileMenuView` differentiate between menu dismissals and actual user
  // interactions. See `actionable_item_clicked_`.
  // TODO(crbug.com/433727015): Ensure all actionable item clicks are recorded.
  void OnActionableItemClicked(ActionableItem item);

  Profile& profile() const { return *profile_; }

  // Return maximal height for the view after which it becomes scrollable.
  // TODO(crbug.com/40587757): remove when a general solution is available.
  int GetMaxHeight() const;

  bool perform_menu_actions() const { return perform_menu_actions_; }
  void set_perform_menu_actions_for_testing(bool perform_menu_actions) {
    perform_menu_actions_ = perform_menu_actions;
  }
  bool actionable_item_clicked() const { return actionable_item_clicked_; }

  views::MdTextButton* GetIdentityButtonForTesting() {
    return identity_button_;
  }
  views::View* selectable_profiles_container_for_testing() {
    return selectable_profiles_container_;
  }
  views::View* profile_mgmt_features_container_for_testing() {
    return profile_mgmt_features_container_;
  }

 private:
  class AXMenuWidgetObserver;

  friend class ProfileMenuCoordinator;
  friend class ProfileMenuViewExtensionsTest;

  void Reset();
  void OnWindowClosing();

  // Requests focus for the first profile in the 'Other profiles' section (if it
  // exists).
  void FocusFirstProfileButton();

  // views::BubbleDialogDelegateView:
  void Init() final;

  // content::WebContentsDelegate:
  bool HandleContextMenu(content::RenderFrameHost& render_frame_host,
                         const content::ContextMenuParams& params) override;

  void ButtonPressed(views::Button::PressedCallback::Callback action,
                     const ui::Event& event);

  void CreateAXWidgetObserver(views::Widget* widget);

  std::unique_ptr<HoverButton> CreateMenuRowButton(
      views::Button::PressedCallback::Callback action,
      std::unique_ptr<views::View> icon_view,
      const std::u16string& text,
      int icon_offset = 0,
      user_education::DisplayNewBadge display_new_badge = {});

  const raw_ref<Profile> profile_;

  // `anchor_view_` usually lives in a separate Views hierarchy than the menu
  // view. Use a ViewTracker to avoid potential UAF crashes.
  views::ViewTracker anchor_view_;

  // Component containers.
  raw_ptr<views::View> identity_info_container_ = nullptr;
  raw_ptr<views::View> features_container_ = nullptr;
  raw_ptr<views::View> profile_mgmt_separator_container_ = nullptr;
  raw_ptr<views::View> profile_mgmt_heading_container_ = nullptr;
  raw_ptr<views::View> selectable_profiles_container_ = nullptr;
  raw_ptr<views::View> profile_mgmt_features_separator_container_ = nullptr;
  raw_ptr<views::View> profile_mgmt_features_container_ = nullptr;

  // Child components of `identity_info_container_`.
  raw_ptr<views::MdTextButton> identity_button_ = nullptr;

  // The first profile button that should be focused when the menu is opened
  // using a key accelerator.
  raw_ptr<views::Button> first_profile_button_ = nullptr;

  // May be disabled by tests that only watch to histogram records and don't
  // care about actual actions.
  bool perform_menu_actions_ = true;

  // True if a user clicked an actionable item and the click was recorded via
  // `OnActionableItemClicked`. This flag helps `ProfileMenuView`
  // distinguish between users dismissing the menu (e.g., via the Escape key or
  // by clicking outside) and performing an explicit action. Menu dismissals
  // (when this flag is false) trigger a HaTS survey.
  bool actionable_item_clicked_ = false;

  CloseBubbleOnTabActivationHelper close_bubble_helper_;

  // Actual heading string would be set by children classes.
  std::u16string profile_mgmt_heading_;

  std::unique_ptr<AXMenuWidgetObserver> ax_widget_observer_;

  base::WeakPtrFactory<ProfileMenuViewBase> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_PROFILES_PROFILE_MENU_VIEW_BASE_H_
