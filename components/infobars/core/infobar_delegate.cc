// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/infobars/core/infobar_delegate.h"

#include <optional>
#include <string>

#include "build/build_config.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_manager.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/vector_icon_types.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
#include "ui/color/color_id.h"
#endif

namespace infobars {

const int InfoBarDelegate::kNoIconID = 0;

InfoBarDelegate::~InfoBarDelegate() = default;

InfoBarDelegate::InfobarPriority InfoBarDelegate::GetPriority() const {
  return InfobarPriority::kDefault;
}

int InfoBarDelegate::GetIconId() const {
  return kNoIconID;
}

const gfx::VectorIcon& InfoBarDelegate::GetVectorIcon() const {
  return gfx::VectorIcon::EmptyIcon();
}

ui::ImageModel InfoBarDelegate::GetIcon() const {
#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)
  const gfx::VectorIcon& vector_icon = GetVectorIcon();
  if (!vector_icon.is_empty()) {
    return ui::ImageModel::FromVectorIcon(vector_icon, ui::kColorInfoBarIcon,
                                          20);
  }
#endif

  int icon_id = GetIconId();
  return icon_id == kNoIconID
             ? ui::ImageModel()
             : ui::ImageModel::FromImage(
                   ui::ResourceBundle::GetSharedInstance().GetNativeImageNamed(
                       icon_id));
}

std::u16string InfoBarDelegate::GetLinkText() const {
  return std::u16string();
}

GURL InfoBarDelegate::GetLinkURL() const {
  return GURL();
}

std::optional<std::u16string> InfoBarDelegate::GetLinkAccessibleText() const {
  return std::nullopt;
}

bool InfoBarDelegate::EqualsDelegate(InfoBarDelegate* delegate) const {
  return false;
}

bool InfoBarDelegate::ShouldExpire(const NavigationDetails& details) const {
  return details.is_navigation_to_different_page &&
         !details.did_replace_entry &&
         // This next condition ensures a navigation that passes the above
         // conditions doesn't dismiss infobars added while that navigation was
         // already in process.  We carve out an exception for reloads since we
         // want reloads to dismiss infobars, but they will have unchanged entry
         // IDs.
         ((nav_entry_id_ != details.entry_id) || details.is_reload);
}

bool InfoBarDelegate::LinkClicked(
    ui::mojom::WindowOpenDisposition disposition) {
  // The infobar may be unattached or animating closed after its owner
  // detached.
  if (infobar() && infobar()->owner()) {
    infobar()->owner()->OpenURL(GetLinkURL(), disposition);
  }

  return false;
}

void InfoBarDelegate::InfoBarDismissed() {}

bool InfoBarDelegate::IsCloseable() const {
  return true;
}

bool InfoBarDelegate::ShouldAnimate() const {
  return true;
}

bool InfoBarDelegate::ShouldHideInFullscreen() const {
  return false;
}

ConfirmInfoBarDelegate* InfoBarDelegate::AsConfirmInfoBarDelegate() {
  return const_cast<ConfirmInfoBarDelegate*>(
      static_cast<const InfoBarDelegate*>(this)->AsConfirmInfoBarDelegate());
}

const ConfirmInfoBarDelegate* InfoBarDelegate::AsConfirmInfoBarDelegate()
    const {
  return nullptr;
}

ThemeInstalledInfoBarDelegate*
InfoBarDelegate::AsThemePreviewInfobarDelegate() {
  return nullptr;
}

#if BUILDFLAG(IS_IOS)
translate::TranslateInfoBarDelegate*
InfoBarDelegate::AsTranslateInfoBarDelegate() {
  return nullptr;
}
#endif

InfoBarDelegate::InfoBarDelegate() = default;

}  // namespace infobars
