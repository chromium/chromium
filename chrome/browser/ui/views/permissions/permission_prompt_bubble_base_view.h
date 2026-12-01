// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PERMISSIONS_PERMISSION_PROMPT_BUBBLE_BASE_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_PERMISSIONS_PERMISSION_PROMPT_BUBBLE_BASE_VIEW_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/url_identity.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_base_view.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_style.h"
#include "components/permissions/permission_prompt.h"
#include "components/permissions/permission_util.h"
#include "components/permissions/resolvers/permission_prompt_options.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"

namespace content {
class WebContents;
}

namespace permissions {
enum class PermissionAction;
enum class RequestType;
}  // namespace permissions

constexpr int DISTANCE_BUTTON_VERTICAL = 8;

// Base bubble view that prompts the user to grant or deny a permission request
// from a website. Should not be used directly, instead create one of the more
// specific subclasses.
// ----------------------------------------------
// |                                       [ X ]|
// | Prompt title                               |
// | ------------------------------------------ |
// | Extra text                                 |
// | ------------------------------------------ |
// |                        [ Block ] [ Allow ] |
// ----------------------------------------------
class PermissionPromptBubbleBaseView : public PermissionPromptBaseView {
  METADATA_HEADER(PermissionPromptBubbleBaseView, PermissionPromptBaseView)

 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kMainViewId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kBlockButtonElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kAllowButtonElementId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kAllowOnceButtonElementId);
  PermissionPromptBubbleBaseView(
      content::WebContents* web_contents,
      base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate,
      PermissionPromptStyle prompt_style);
  PermissionPromptBubbleBaseView(const PermissionPromptBubbleBaseView&) =
      delete;
  PermissionPromptBubbleBaseView& operator=(
      const PermissionPromptBubbleBaseView&) = delete;
  ~PermissionPromptBubbleBaseView() override;

  // Dialog button identifiers used to specify which buttons to show the user.
  enum class PermissionDialogButton {
    kAccept = 0,
    kAcceptOnce = 1,
    kDeny = 2,
    kNum = kDeny,
  };

  virtual void Show();

  // Anchors the bubble to the view or rectangle returned from
  // bubble_anchor_util::GetPageInfoAnchorConfiguration.
  void UpdateAnchorPosition();

  void ShowWidget();

  void ClosingPermission();

  // Records whether the bubble is being opened as a direct result of a user
  // action (e.g. pressing the permission chip), as opposed to opening
  // automatically. Must be called before `Show()`. The base class does not use
  // this; subclasses may use it to decide whether to take focus when shown.
  void set_opened_by_user(bool opened_by_user);
  bool opened_by_user() const { return opened_by_user_; }

  // views::BubbleDialogDelegateView:
  bool ShouldShowCloseButton() const override;

  // PermissionPromptBaseView:
  void RunButtonCallback(int button_id) override;

  virtual PromptOptions GetPromptOptions() const;

  std::u16string GetPermissionFragmentForTesting() const;

 protected:
  void CreatePermissionButtons(const std::u16string& allow_always_text,
                               const std::u16string& block_text);
  void CreateExtraTextLabel(const std::u16string& extra_text);

  void CreateWidget();

  base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate() const {
    return delegate_;
  }

  // Determines whether the current request should also display an
  // "Allow only this time" option in addition to the "Allow on every visit"
  // option.
  static bool IsOneTimePermission(
      permissions::PermissionPrompt::Delegate& delegate);

  PermissionDialogButton GetPermissionDialogButton(int button_id) {
    return static_cast<PermissionDialogButton>(button_id);
  }

 private:
  void SetPromptStyle(PermissionPromptStyle prompt_style);

  // Convenience methods to convert enum class values to an int used as ViewId
  // and vice-versa.
  static int GetViewId(PermissionDialogButton button) {
    return static_cast<int>(button);
  }

  base::WeakPtr<permissions::PermissionPrompt::Delegate> delegate_;

  PermissionPromptStyle prompt_style_;

  const bool is_one_time_permission_;

  bool opened_by_user_ = false;
};

#endif  // CHROME_BROWSER_UI_VIEWS_PERMISSIONS_PERMISSION_PROMPT_BUBBLE_BASE_VIEW_H_
