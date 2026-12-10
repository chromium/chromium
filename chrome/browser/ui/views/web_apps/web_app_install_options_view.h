// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_WEB_APPS_WEB_APP_INSTALL_OPTIONS_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_WEB_APPS_WEB_APP_INSTALL_OPTIONS_VIEW_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_flow_dialog_delegate.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/views/view.h"
#include "url/gurl.h"

namespace views {
class Checkbox;
class ImageView;
class Label;
}  // namespace views

namespace web_app {

// A view that presents installation options to the user.
// The content varies based on the platform (InstallOsType).
class WebAppInstallOptionsView : public views::View {
  METADATA_HEADER(WebAppInstallOptionsView, views::View)
 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kViewId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kAppIconViewId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kAppTitleLabelId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kOriginLabelId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kArrowViewId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kDestinationIconViewId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kDestinationLabelId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kCreateShortcutCheckboxId);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kPinToTaskbarCheckboxId);

  // Encapsulates the parameters required to construct a
  // WebAppInstallOptionsView.
  struct OptionsData {
    OptionsData();
    OptionsData(OptionsData&&) noexcept;
    OptionsData(const OptionsData&) = delete;
    OptionsData& operator=(const OptionsData&) = delete;
    ~OptionsData();

    InstallOsType os_type = InstallOsType::kOther;
    std::u16string title;
    gfx::ImageSkia icon_image;
    gfx::ImageSkia large_icon_image;
    bool is_maskable = false;
    GURL start_url;
    std::optional<ui::ImageModel> folder_image_model;
    std::optional<std::u16string> folder_label;
  };

  static std::unique_ptr<WebAppInstallOptionsView> Create(
      OptionsData options_data);
  ~WebAppInstallOptionsView() override;

  WebAppInstallOptionsView(const WebAppInstallOptionsView&) = delete;
  WebAppInstallOptionsView& operator=(const WebAppInstallOptionsView&) = delete;

  // Returns true if the "Pin to shelf" option is checked.
  // Only applicable for kCrOS.
  bool IsPinToShelfChecked() const;

  void SetPinToShelfCheckedForTesting(bool checked);

  // Updates the displayed app title for platforms that show it in the options
  // step (kMac and kCros). Trims leading and trailing whitespace.
  void SetAppTitle(std::u16string_view title);

  // Returns true if the "Add desktop shortcut" option is checked.
  // Only applicable for kWin.
  bool IsAddDesktopShortcutChecked() const;

  // Returns true if the "Pin to Task Bar" option is checked.
  // Only applicable for kWin.
  bool IsPinToTaskBarChecked() const;

  void SetAddDesktopShortcutCheckedForTesting(bool checked);
  void SetPinToTaskBarCheckedForTesting(bool checked);

  base::WeakPtr<WebAppInstallOptionsView> GetWeakPtr();

 private:
  explicit WebAppInstallOptionsView(OptionsData options_data);
  void MaybeApplyOsIconMasking(const gfx::ImageSkia& icon_image,
                               bool is_maskable);
  void OnIconMaskingCompleteWithShadow(SkBitmap masked_bitmap);

  raw_ptr<views::Checkbox> pin_to_shelf_checkbox_ = nullptr;
  raw_ptr<views::Checkbox> add_desktop_shortcut_checkbox_ = nullptr;
  raw_ptr<views::Checkbox> pin_to_task_bar_checkbox_ = nullptr;
  raw_ptr<views::ImageView> icon_view_ = nullptr;
  raw_ptr<views::Label> app_title_label_ = nullptr;

  base::WeakPtrFactory<WebAppInstallOptionsView> weak_ptr_factory_{this};
};

}  // namespace web_app

#endif  // CHROME_BROWSER_UI_VIEWS_WEB_APPS_WEB_APP_INSTALL_OPTIONS_VIEW_H_
