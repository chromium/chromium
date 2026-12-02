// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_toolbar/icon_table.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "build/branding_buildflags.h"
#include "build/buildflag.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/glic/browser_ui/glic_vector_icon_manager.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/ui/webui/util/image_util.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/icon_table_fetcher.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/known_resource_images.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/vector_icons/vector_icons.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/skia_util.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/vector_icons.h"

class SkBitmap;

using toolbar_ui_api::mojom::IconType;

namespace webui_toolbar {

namespace {

struct IconInfo {
  std::string_view name_or_url;
  IconType type;
};

// Mapping from vector_icon objects to info on how to render them on the
// WebUI end. Note that the VectorIcon is the /key/.
//
// Icons shown by the permission chip (see `WebUIPermissionChip`) must map to
// the `webui-toolbar-shared` iconset: the chip is also used by the contextual
// tasks toolbar, which doesn't load the `webui-toolbar` iconset.
const base::flat_map<const gfx::VectorIcon*, IconInfo>& KnownIcons() {
  static base::NoDestructor<base::flat_map<const gfx::VectorIcon*, IconInfo>>
      table({
          {{&glic::GlicVectorIconManager::GetVectorIcon(
               IDR_GLIC_BUTTON_VECTOR_ICON)},
           {"webui-toolbar:glic_button_old", IconType::kIconSet}},
          {{&kAccountBoxIcon},
           {"webui-toolbar:account_box", IconType::kIconSet}},
          {{&kAccountBoxOldIcon},
           {"webui-toolbar:account_box", IconType::kIconSet}},
          {{&kArrowDownwardAltIcon},
           {"webui-toolbar:arrow_downward_alt", IconType::kIconSet}},
          {{&kBookmarksSidePanelRefreshOldIcon},
           {"webui-toolbar:hotel_class", IconType::kIconSet}},
          {{&kCastChromeRefreshOldIcon},
           {"webui-toolbar:cast", IconType::kIconSet}},
          {{&kCastIcon}, {"webui-toolbar:cast", IconType::kIconSet}},
          {{&kCodeIcon}, {"webui-toolbar:code_16", IconType::kIconSet}},
          {{&kCreditCardChromeRefreshOldIcon},
           {"webui-toolbar:credit_card", IconType::kIconSet}},
          {{&kCreditCardIcon},
           {"webui-toolbar:credit_card", IconType::kIconSet}},
          {{&kCursorSparkIcon},
           {"webui-toolbar:cursor_spark", IconType::kIconSet}},
          {{&kDeleteIcon}, {"webui-toolbar:delete", IconType::kIconSet}},
          {{&kDeveloperToolsOldIcon},
           {"webui-toolbar:code_16", IconType::kIconSet}},
          {{&kDevicesChromeRefreshOldIcon},
           {"webui-toolbar:devices_16", IconType::kIconSet}},
          {{&kDevicesIcon}, {"webui-toolbar:devices_16", IconType::kIconSet}},
          {{&kDockToLeftOldIcon},
           {"webui-toolbar:dock_to_left_old", IconType::kIconSet}},
          {{&kDockToRightIcon},
           {"webui-toolbar:dock_to_right", IconType::kIconSet}},
          {{&kDockToRightSparkCustomIcon},
           {"webui-toolbar:dock_to_right_spark_custom", IconType::kIconSet}},
          {{&kDownloadIcon}, {"webui-toolbar:download_24", IconType::kIconSet}},
          {{&kDownloadInProgressChromeRefreshOldIcon},
           {"webui-toolbar:arrow_downward_alt", IconType::kIconSet}},
          {{&kDownloadInProgressTouchOldIcon},
           {"webui-toolbar:arrow_downward_alt", IconType::kIconSet}},
          {{&kDownloadToolbarButtonChromeRefreshOldIcon},
           {"webui-toolbar:download_24", IconType::kIconSet}},
          {{&kDownloadToolbarButtonTouchOldIcon},
           {"webui-toolbar:download_24", IconType::kIconSet}},
          {{&kEditIcon}, {"webui-toolbar:edit_24", IconType::kIconSet}},
          {{&kFileSaveChromeRefreshOldIcon},
           {"webui-toolbar:file_save", IconType::kIconSet}},
          {{&kFileSaveIcon}, {"webui-toolbar:file_save", IconType::kIconSet}},
          {{&kGTranslateIcon},
           {"webui-toolbar:g_translate_16", IconType::kIconSet}},
          {{&kHotelClassIcon},
           {"webui-toolbar:hotel_class", IconType::kIconSet}},
          {{&kIncognitoIcon}, {"webui-toolbar:incognito", IconType::kIconSet}},
          {{&kIncognitoRefreshMenuOldIcon},
           {"webui-toolbar:incognito", IconType::kIconSet}},
          {{&kInfoIcon}, {"webui-toolbar:info", IconType::kIconSet}},
          {{&kInstallDesktopChromeRefreshOldIcon},
           {"webui-toolbar-shared:install_desktop", IconType::kIconSet}},
          {{&kKeyOldIcon},
           {"webui-toolbar-shared:vpn_key", IconType::kIconSet}},
          {{&kLinkChromeRefreshOldIcon},
           {"webui-toolbar:link", IconType::kIconSet}},
          {{&kListAltIcon}, {"webui-toolbar:list_alt", IconType::kIconSet}},
          {{&kManageSearchIcon},
           {"webui-toolbar:manage_search", IconType::kIconSet}},
          {{&kMenuBookChromeRefreshOldIcon},
           {"webui-toolbar:menu_book", IconType::kIconSet}},
          {{&kMenuBookIcon}, {"webui-toolbar:menu_book", IconType::kIconSet}},
          {{&kOpenInNewChromeRefreshOldIcon},
           {"webui-toolbar:open_in_new_24", IconType::kIconSet}},
          {{&kOpenInNewIcon},
           {"webui-toolbar:open_in_new_24", IconType::kIconSet}},
          {{&kPerformanceSpeedometerOldIcon},
           {"webui-toolbar:speed", IconType::kIconSet}},
          {{&kPersonFilledIcon},
           {"webui-toolbar:person_filled", IconType::kIconSet}},
          {{&kPersonFilledPaddedSmallOldIcon},
           {"webui-toolbar:person_filled", IconType::kIconSet}},
          {{&kPrintIcon}, {"webui-toolbar:print_16", IconType::kIconSet}},
          {{&kPrintMenuOldIcon},
           {"webui-toolbar:print_16", IconType::kIconSet}},
          {{&kQrCodeChromeRefreshOldIcon},
           {"webui-toolbar:qr_code", IconType::kIconSet}},
          {{&kQrCodeIcon}, {"webui-toolbar:qr_code", IconType::kIconSet}},
          {{&kReadingListOldIcon},
           {"webui-toolbar:list_alt", IconType::kIconSet}},
          {{&kSpeedIcon}, {"webui-toolbar:speed", IconType::kIconSet}},
          {{&kTabSearchTabStripOldIcon},
           {"webui-toolbar:manage_search", IconType::kIconSet}},
          {{&kTaskSparkIcon}, {"webui-toolbar:task_spark", IconType::kIconSet}},
          {{&kTaskSparkOldIcon},
           {"webui-toolbar:task_spark_old", IconType::kIconSet}},
          {{&kTrashCanRefreshOldIcon},
           {"webui-toolbar:delete", IconType::kIconSet}},
          {{&kVpnKeyFilledIcon},
           {"webui-toolbar-shared:vpn_key", IconType::kIconSet}},
          {{&kWalletIcon}, {"webui-toolbar:wallet_24", IconType::kIconSet}},
          {{&kZoomInIcon}, {"webui-toolbar:zoom_in", IconType::kIconSet}},
          {{&kZoomInOldIcon}, {"webui-toolbar:zoom_in", IconType::kIconSet}},
          {{&kZoomMinusChromeRefreshOldIcon},
           {"webui-toolbar:zoom_out_24", IconType::kIconSet}},
          {{&kZoomMinusMenuRefreshOldIcon},
           {"webui-toolbar:zoom_out_24", IconType::kIconSet}},
          {{&kZoomMinusOldIcon},
           {"webui-toolbar:zoom_out_24", IconType::kIconSet}},
          {{&kZoomOutIcon}, {"webui-toolbar:zoom_out_24", IconType::kIconSet}},
          {{&kZoomPlusChromeRefreshOldIcon},
           {"webui-toolbar:zoom_in", IconType::kIconSet}},
          {{&kZoomPlusMenuRefreshOldIcon},
           {"webui-toolbar:zoom_in", IconType::kIconSet}},
          {{&omnibox::kBookmarkChromeRefreshOldIcon},
           {"webui-toolbar:star", IconType::kIconSet}},
          {{&omnibox::kCalculatorChromeRefreshOldIcon},
           {"webui-toolbar:equal", IconType::kIconSet}},
          {{&omnibox::kChromeProductIcon},
           {"webui-toolbar:chrome_product", IconType::kIconSet}},
          {{&omnibox::kConversionPathIcon},
           {"webui-toolbar:conversion_path", IconType::kIconSet}},
          {{&omnibox::kDomainIcon},
           {"webui-toolbar:domain", IconType::kIconSet}},
          {{&omnibox::kEnterpriseOldIcon},
           {"webui-toolbar:domain", IconType::kIconSet}},
          {{&omnibox::kEqualIcon}, {"webui-toolbar:equal", IconType::kIconSet}},
          {{&omnibox::kExtensionAppOldIcon},
           {"webui-toolbar:extension_filled", IconType::kIconSet}},
          {{&omnibox::kExtensionFilledIcon},
           {"webui-toolbar:extension_filled", IconType::kIconSet}},
          {{&omnibox::kFindInPageChromeRefreshOldIcon},
           {"webui-toolbar:find_in_page", IconType::kIconSet}},
          {{&omnibox::kFindInPageIcon},
           {"webui-toolbar:find_in_page", IconType::kIconSet}},
          {{&omnibox::kHttpChromeRefreshOldIcon},
           {"webui-toolbar:info", IconType::kIconSet}},
          {{&omnibox::kHttpOldIcon},
           {"webui-toolbar:info", IconType::kIconSet}},
          {{&omnibox::kInfoIcon}, {"webui-toolbar:info", IconType::kIconSet}},
          {{&omnibox::kJourneysChromeRefreshOldIcon},
           {"webui-toolbar:conversion_path", IconType::kIconSet}},
          {{&omnibox::kNotesSparkIcon},
           {"webui-toolbar:notes_spark", IconType::kIconSet}},
          {{&omnibox::kNotesSparkOldIcon},
           {"webui-toolbar:notes_spark", IconType::kIconSet}},
          {{&omnibox::kPageChromeRefreshOldIcon},
           {"webui-toolbar:public", IconType::kIconSet}},
          {{&omnibox::kPageInfoCustomIcon},
           {"webui-toolbar:page_info_custom", IconType::kIconSet}},
          {{&omnibox::kProductChromeRefreshOldIcon},
           {"webui-toolbar:chrome_product", IconType::kIconSet}},
          {{&omnibox::kPublicIcon},
           {"webui-toolbar:public", IconType::kIconSet}},
          {{&omnibox::kSearchSparkIcon},
           {"webui-toolbar:search_spark", IconType::kIconSet}},
          {{&omnibox::kSearchSparkOldIcon},
           {"webui-toolbar:search_spark", IconType::kIconSet}},
          {{&omnibox::kSecurePageInfoChromeRefreshOldIcon},
           {"webui-toolbar:page_info_custom", IconType::kIconSet}},
          {{&omnibox::kSparkIcon}, {"webui-toolbar:spark", IconType::kIconSet}},
          {{&omnibox::kStarActiveChromeRefreshOldIcon},
           {"webui-toolbar:star_filled", IconType::kIconSet}},
          {{&omnibox::kStarChromeRefreshOldIcon},
           {"webui-toolbar:star", IconType::kIconSet}},
          {{&omnibox::kStarFilledIcon},
           {"webui-toolbar:star_filled", IconType::kIconSet}},
          {{&omnibox::kStarIcon}, {"webui-toolbar:star", IconType::kIconSet}},
          {{&omnibox::kSubdirectoryArrowRightIcon},
           {"webui-toolbar:subdirectory_arrow_right", IconType::kIconSet}},
          {{&omnibox::kSubdirectoryArrowRightOldIcon},
           {"webui-toolbar:subdirectory_arrow_right", IconType::kIconSet}},
          {{&omnibox::kTrendingUpChromeRefreshOldIcon},
           {"webui-toolbar:trending_up", IconType::kIconSet}},
          {{&omnibox::kTrendingUpIcon},
           {"webui-toolbar:trending_up", IconType::kIconSet}},
          {{&vector_icons::kArrowForwardIcon},
           {"webui-toolbar:arrow_forward", IconType::kIconSet}},
          {{&vector_icons::kBusinessChromeRefreshOldIcon},
           {"webui-toolbar:domain", IconType::kIconSet}},
          {{&vector_icons::kCardboardIcon},
           {"webui-toolbar-shared:cardboard", IconType::kIconSet}},
          {{&vector_icons::kCardboardOffIcon},
           {"webui-toolbar-shared:cardboard_off", IconType::kIconSet}},
          {{&vector_icons::kCastConnectedIcon},
           {"webui-toolbar:cast_connected", IconType::kIconSet}},
          {{&vector_icons::kCastIcon},
           {"webui-toolbar:cast", IconType::kIconSet}},
          {{&vector_icons::kCastPauseIcon},
           {"webui-toolbar:cast_pause", IconType::kIconSet}},
          {{&vector_icons::kCastWarningIcon},
           {"webui-toolbar:cast_warning", IconType::kIconSet}},
          {{&vector_icons::kChatIcon},
           {"webui-toolbar:chat", IconType::kIconSet}},
          {{&vector_icons::kChatOldIcon},
           {"webui-toolbar:chat", IconType::kIconSet}},
          {{&vector_icons::kChatSparkIcon},
           {"webui-toolbar:chat_spark", IconType::kIconSet}},
          {{&vector_icons::kChromeExtensionCheckIcon},
           {"webui-toolbar:chrome_extension_check", IconType::kIconSet}},
          {{&vector_icons::kChromeExtensionIcon},
           {"webui-toolbar:chrome_extension", IconType::kIconSet}},
          {{&vector_icons::kChromeExtensionOffIcon},
           {"webui-toolbar:chrome_extension_off", IconType::kIconSet}},
          {{&vector_icons::kCodeIcon},
           {"webui-toolbar-shared:code_24", IconType::kIconSet}},
          {{&vector_icons::kCodeOldIcon},
           {"webui-toolbar-shared:code_24", IconType::kIconSet}},
          {{&vector_icons::kContentPasteIcon},
           {"webui-toolbar-shared:content_paste", IconType::kIconSet}},
          {{&vector_icons::kContentPasteOffIcon},
           {"webui-toolbar-shared:content_paste_off", IconType::kIconSet}},
          {{&vector_icons::kContentPasteOffOldIcon},
           {"webui-toolbar-shared:content_paste_off", IconType::kIconSet}},
          {{&vector_icons::kContentPasteOldIcon},
           {"webui-toolbar-shared:content_paste", IconType::kIconSet}},
          {{&vector_icons::kCropAutoIcon},
           {"webui-toolbar:crop_auto", IconType::kIconSet}},
          {{&vector_icons::kDangerousChromeRefreshOldIcon},
           {"webui-toolbar:dangerous_filled", IconType::kIconSet}},
          {{&vector_icons::kDangerousFilledIcon},
           {"webui-toolbar:dangerous_filled", IconType::kIconSet}},
          {{&vector_icons::kDevicesIcon},
           {"webui-toolbar-shared:devices", IconType::kIconSet}},
          {{&vector_icons::kDevicesOffIcon},
           {"webui-toolbar-shared:devices_off", IconType::kIconSet}},
          {{&vector_icons::kDevicesOffOldIcon},
           {"webui-toolbar-shared:devices_off", IconType::kIconSet}},
          {{&vector_icons::kDevicesOldIcon},
           {"webui-toolbar-shared:devices", IconType::kIconSet}},
          {{&vector_icons::kDomainIcon},
           {"webui-toolbar:domain", IconType::kIconSet}},
          {{&vector_icons::kDraftIcon},
           {"webui-toolbar:draft", IconType::kIconSet}},
          {{&vector_icons::kEditChromeRefreshOldIcon},
           {"webui-toolbar:edit_20", IconType::kIconSet}},
          {{&vector_icons::kEditIcon},
           {"webui-toolbar:edit_20", IconType::kIconSet}},
          {{&vector_icons::kExtensionChromeRefreshOldIcon},
           {"webui-toolbar:chrome_extension", IconType::kIconSet}},
          {{&vector_icons::kExtensionFilledIcon},
           {"webui-toolbar:extension_filled", IconType::kIconSet}},
          {{&vector_icons::kExtensionOffOldIcon},
           {"webui-toolbar:chrome_extension_off", IconType::kIconSet}},
          {{&vector_icons::kExtensionOldIcon},
           {"webui-toolbar:extension_filled", IconType::kIconSet}},
          {{&vector_icons::kExtensionOnOldIcon},
           {"webui-toolbar:chrome_extension_check", IconType::kIconSet}},
          {{&vector_icons::kFeedbackIcon},
           {"webui-toolbar:feedback", IconType::kIconSet}},
          {{&vector_icons::kFeedbackOldIcon},
           {"webui-toolbar:feedback", IconType::kIconSet}},
          {{&vector_icons::kFolderFlippableIcon},
           {"webui-toolbar-shared:folder_flippable", IconType::kIconSet}},
          {{&vector_icons::kFolderChromeRefreshOldIcon},
           {"webui-toolbar-shared:folder_flippable", IconType::kIconSet}},
          {{&vector_icons::kGTranslateIcon},
           {"webui-toolbar:g_translate_20", IconType::kIconSet}},
          {{&vector_icons::kGoogleColorIcon},
           {"webui-toolbar:google_color", IconType::kIconSet}},
          {{&vector_icons::kHandGestureIcon},
           {"webui-toolbar-shared:hand_gesture", IconType::kIconSet}},
          {{&vector_icons::kHandGestureOffIcon},
           {"webui-toolbar-shared:hand_gesture_off", IconType::kIconSet}},
          {{&vector_icons::kHandGestureOffOldIcon},
           {"webui-toolbar-shared:hand_gesture_off", IconType::kIconSet}},
          {{&vector_icons::kHandGestureOldIcon},
           {"webui-toolbar-shared:hand_gesture", IconType::kIconSet}},
          {{&vector_icons::kHistoryChromeRefreshOldIcon},
           {"webui-toolbar:history", IconType::kIconSet}},
          {{&vector_icons::kHistoryIcon},
           {"webui-toolbar:history", IconType::kIconSet}},
          {{&vector_icons::kImageSearchIcon},
           {"webui-toolbar:image_search", IconType::kIconSet}},
          {{&vector_icons::kImageSearchOldIcon},
           {"webui-toolbar:image_search", IconType::kIconSet}},
          {{&vector_icons::kInfoIcon},
           {"webui-toolbar:info", IconType::kIconSet}},
          {{&vector_icons::kInfoRefreshOldIcon},
           {"webui-toolbar:info", IconType::kIconSet}},
          {{&vector_icons::kInsertDriveFileOutlineOldIcon},
           {"webui-toolbar:draft", IconType::kIconSet}},
          {{&vector_icons::kInstallDesktopIcon},
           {"webui-toolbar-shared:install_desktop", IconType::kIconSet}},
          {{&vector_icons::kInstallDesktopOffCustomIcon},
           {"webui-toolbar-shared:install_desktop_off", IconType::kIconSet}},
          {{&vector_icons::kInstallDesktopOldIcon},
           {"webui-toolbar-shared:install_desktop", IconType::kIconSet}},
          {{&vector_icons::kKeyboardArrowDownIcon},
           {"webui-toolbar:keyboard_arrow_down", IconType::kIconSet}},
          {{&vector_icons::kKeyboardLockIcon},
           {"webui-toolbar-shared:keyboard_lock", IconType::kIconSet}},
          {{&vector_icons::kKeyboardLockOffIcon},
           {"webui-toolbar-shared:keyboard_lock_off", IconType::kIconSet}},
          {{&vector_icons::kKeyboardLockOffOldIcon},
           {"webui-toolbar-shared:keyboard_lock_off", IconType::kIconSet}},
          {{&vector_icons::kKeyboardLockOldIcon},
           {"webui-toolbar-shared:keyboard_lock", IconType::kIconSet}},
          {{&vector_icons::kLinkIcon},
           {"webui-toolbar:link", IconType::kIconSet}},
          {{&vector_icons::kLocationOffChromeRefreshOldIcon},
           {"webui-toolbar-shared:location_off", IconType::kIconSet}},
          {{&vector_icons::kLocationOffIcon},
           {"webui-toolbar-shared:location_off", IconType::kIconSet}},
          {{&vector_icons::kLocationOnChromeRefreshOldIcon},
           {"webui-toolbar-shared:location_on", IconType::kIconSet}},
          {{&vector_icons::kLocationOnIcon},
           {"webui-toolbar-shared:location_on", IconType::kIconSet}},
          {{&vector_icons::kMailAsteriskIcon},
           {"webui-toolbar:mail_asterisk", IconType::kIconSet}},
          {{&vector_icons::kMediaRouterActiveChromeRefreshOldIcon},
           {"webui-toolbar:cast_connected", IconType::kIconSet}},
          {{&vector_icons::kMediaRouterIdleChromeRefreshOldIcon},
           {"webui-toolbar:cast", IconType::kIconSet}},
          {{&vector_icons::kMediaRouterPausedOldIcon},
           {"webui-toolbar:cast_pause", IconType::kIconSet}},
          {{&vector_icons::kMediaRouterWarningChromeRefreshOldIcon},
           {"webui-toolbar:cast_warning", IconType::kIconSet}},
          {{&vector_icons::kMicChromeRefreshOldIcon},
           {"webui-toolbar-shared:mic", IconType::kIconSet}},
          {{&vector_icons::kMicFilledIcon},
           {"webui-toolbar:mic_filled", IconType::kIconSet}},
          {{&vector_icons::kMicIcon},
           {"webui-toolbar-shared:mic", IconType::kIconSet}},
          {{&vector_icons::kMicOffChromeRefreshOldIcon},
           {"webui-toolbar-shared:mic_off", IconType::kIconSet}},
          {{&vector_icons::kMicOffIcon},
           {"webui-toolbar-shared:mic_off", IconType::kIconSet}},
          {{&vector_icons::kMicOldIcon},
           {"webui-toolbar:mic_filled", IconType::kIconSet}},
          {{&vector_icons::kMidiChromeRefreshOldIcon},
           {"webui-toolbar-shared:piano", IconType::kIconSet}},
          {{&vector_icons::kMidiOffChromeRefreshOldIcon},
           {"webui-toolbar-shared:piano_off", IconType::kIconSet}},
          {{&vector_icons::kMouseLockIcon},
           {"webui-toolbar-shared:mouse_lock", IconType::kIconSet}},
          {{&vector_icons::kMouseLockOffIcon},
           {"webui-toolbar-shared:mouse_lock_off", IconType::kIconSet}},
          {{&vector_icons::kNoEncryptionIcon},
           {"webui-toolbar:no_encryption", IconType::kIconSet}},
          {{&vector_icons::kNoEncryptionOldIcon},
           {"webui-toolbar:no_encryption", IconType::kIconSet}},
          {{&vector_icons::kNotSecureWarningChromeRefreshOldIcon},
           {"webui-toolbar:warning", IconType::kIconSet}},
          {{&vector_icons::kNotificationsChromeRefreshOldIcon},
           {"webui-toolbar-shared:notifications", IconType::kIconSet}},
          {{&vector_icons::kNotificationsIcon},
           {"webui-toolbar-shared:notifications", IconType::kIconSet}},
          {{&vector_icons::kNotificationsOffChromeRefreshOldIcon},
           {"webui-toolbar-shared:notifications_off", IconType::kIconSet}},
          {{&vector_icons::kNotificationsOffIcon},
           {"webui-toolbar-shared:notifications_off", IconType::kIconSet}},
          {{&vector_icons::kPasskeyIcon},
           {"webui-toolbar-shared:passkey", IconType::kIconSet}},
          {{&vector_icons::kPasskeyOldIcon},
           {"webui-toolbar-shared:passkey", IconType::kIconSet}},
          {{&vector_icons::kPasswordManagerIcon},
           {"webui-toolbar-shared:password_manager", IconType::kIconSet}},
          {{&vector_icons::kPasswordManagerOldIcon},
           {"webui-toolbar-shared:password_manager", IconType::kIconSet}},
          {{&vector_icons::kPauseFilledIcon},
           {"webui-toolbar:pause_filled", IconType::kIconSet}},
          {{&vector_icons::kPauseOldIcon},
           {"webui-toolbar:pause_filled", IconType::kIconSet}},
          {{&vector_icons::kPianoIcon},
           {"webui-toolbar-shared:piano", IconType::kIconSet}},
          {{&vector_icons::kPianoOffIcon},
           {"webui-toolbar-shared:piano_off", IconType::kIconSet}},
          {{&vector_icons::kPlayArrowChromeRefreshOldIcon},
           {"webui-toolbar:play_arrow", IconType::kIconSet}},
          {{&vector_icons::kPlayArrowFilledFlippableIcon},
           {"webui-toolbar:play_arrow", IconType::kIconSet}},
          {{&vector_icons::kPlayArrowIcon},
           {"webui-toolbar:play_arrow", IconType::kIconSet}},
          {{&vector_icons::kPlayArrowOldIcon},
           {"webui-toolbar:play_arrow", IconType::kIconSet}},
          {{&vector_icons::kPointerLockOffOldIcon},
           {"webui-toolbar-shared:mouse_lock_off", IconType::kIconSet}},
          {{&vector_icons::kPointerLockOldIcon},
           {"webui-toolbar-shared:mouse_lock", IconType::kIconSet}},
          {{&vector_icons::kScienceIcon},
           {"webui-toolbar:science", IconType::kIconSet}},
          {{&vector_icons::kScienceOldIcon},
           {"webui-toolbar:science", IconType::kIconSet}},
          {{&vector_icons::kScreenRecordIcon},
           {"webui-toolbar:screen_record", IconType::kIconSet}},
          {{&vector_icons::kScreenRecordOldIcon},
           {"webui-toolbar:screen_record", IconType::kIconSet}},
          {{&vector_icons::kSearchChromeRefreshOldIcon},
           {"webui-toolbar:search", IconType::kIconSet}},
          {{&vector_icons::kSearchIcon},
           {"webui-toolbar:search", IconType::kIconSet}},
          {{&vector_icons::kSearchOldIcon},
           {"webui-toolbar:search_old", IconType::kIconSet}},
          {{&vector_icons::kSensorsChromeRefreshOldIcon},
           {"webui-toolbar-shared:sensors", IconType::kIconSet}},
          {{&vector_icons::kSensorsIcon},
           {"webui-toolbar-shared:sensors", IconType::kIconSet}},
          {{&vector_icons::kSensorsOffChromeRefreshOldIcon},
           {"webui-toolbar-shared:sensors_off", IconType::kIconSet}},
          {{&vector_icons::kSensorsOffIcon},
           {"webui-toolbar-shared:sensors_off", IconType::kIconSet}},
          {{&vector_icons::kShieldIcon},
           {"webui-toolbar:shield", IconType::kIconSet}},
          {{&vector_icons::kShieldQuestionIcon},
           {"webui-toolbar:shield_question", IconType::kIconSet}},
          {{&vector_icons::kShoppingBagIcon},
           {"webui-toolbar:shopping_bag", IconType::kIconSet}},
          {{&vector_icons::kShoppingBagOldIcon},
           {"webui-toolbar:shopping_bag", IconType::kIconSet}},
          {{&vector_icons::kShoppingBagRefreshOldIcon},
           {"webui-toolbar:shopping_bag", IconType::kIconSet}},
          {{&vector_icons::kShoppingmodeIcon},
           {"webui-toolbar:shoppingmode", IconType::kIconSet}},
          {{&vector_icons::kShoppingmodeOldIcon},
           {"webui-toolbar:shoppingmode", IconType::kIconSet}},
          {{&vector_icons::kStopCircleIcon},
           {"webui-toolbar:stop_circle", IconType::kIconSet}},
          {{&vector_icons::kStopCircleOldIcon},
           {"webui-toolbar:stop_circle", IconType::kIconSet}},
          {{&vector_icons::kStorageAccessOffOldIcon},
           {"webui-toolbar-shared:vr180_create2d_off", IconType::kIconSet}},
          {{&vector_icons::kStorageAccessOldIcon},
           {"webui-toolbar-shared:vr180_create2d", IconType::kIconSet}},
          {{&vector_icons::kStorefrontIcon},
           {"webui-toolbar:storefront", IconType::kIconSet}},
          {{&vector_icons::kStorefrontOldIcon},
           {"webui-toolbar:storefront", IconType::kIconSet}},
          {{&vector_icons::kTableChartIcon},
           {"webui-toolbar:table_chart", IconType::kIconSet}},
          {{&vector_icons::kTouchpadMouseIcon},
           {"webui-toolbar-shared:touchpad_mouse", IconType::kIconSet}},
          {{&vector_icons::kTouchpadMouseOffIcon},
           {"webui-toolbar-shared:touchpad_mouse_off", IconType::kIconSet}},
          {{&vector_icons::kTouchpadMouseOffOldIcon},
           {"webui-toolbar-shared:touchpad_mouse_off", IconType::kIconSet}},
          {{&vector_icons::kTouchpadMouseOldIcon},
           {"webui-toolbar-shared:touchpad_mouse", IconType::kIconSet}},
          {{&vector_icons::kVideocamChromeRefreshOldIcon},
           {"webui-toolbar-shared:videocam", IconType::kIconSet}},
          {{&vector_icons::kVideocamIcon},
           {"webui-toolbar-shared:videocam", IconType::kIconSet}},
          {{&vector_icons::kVideocamOffChromeRefreshOldIcon},
           {"webui-toolbar-shared:videocam_off", IconType::kIconSet}},
          {{&vector_icons::kVideocamOffIcon},
           {"webui-toolbar-shared:videocam_off", IconType::kIconSet}},
          {{&vector_icons::kVr180Create2dIcon},
           {"webui-toolbar-shared:vr180_create2d", IconType::kIconSet}},
          {{&vector_icons::kVr180Create2dOffIcon},
           {"webui-toolbar-shared:vr180_create2d_off", IconType::kIconSet}},
          {{&vector_icons::kVrHeadsetChromeRefreshOldIcon},
           {"webui-toolbar-shared:cardboard", IconType::kIconSet}},
          {{&vector_icons::kVrHeadsetOffChromeRefreshOldIcon},
           {"webui-toolbar-shared:cardboard_off", IconType::kIconSet}},
          {{&vector_icons::kWarningIcon},
           {"webui-toolbar:warning", IconType::kIconSet}},
          {{&vector_icons::kWebAssetSparkIcon},
           {"webui-toolbar:web_asset_spark", IconType::kIconSet}},
          {{&views::kEyeCrossedRefreshOldIcon},
           {"webui-toolbar:visibility_off", IconType::kIconSet}},
          {{&views::kEyeRefreshOldIcon},
           {"webui-toolbar:visibility", IconType::kIconSet}},
          {{&views::kInfoChromeRefreshOldIcon},
           {"webui-toolbar:info", IconType::kIconSet}},
          {{&views::kInfoIcon}, {"webui-toolbar:info", IconType::kIconSet}},
          {{&views::kVisibilityIcon},
           {"webui-toolbar:visibility", IconType::kIconSet}},
          {{&views::kVisibilityOffIcon},
           {"webui-toolbar:visibility_off", IconType::kIconSet}},

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
          {{&vector_icons::kAudioSparkIcon},
           {"internal-icons:audio_spark", IconType::kIconSet}},
          {{&vector_icons::kFastForwardCircleSparkIcon},
           {"internal-icons:fast_forward_circle_spark", IconType::kIconSet}},
          {{&vector_icons::kGoogleLensMonochromeLogoIcon},
           {"internal-icons:google_lens_monochrome_logo", IconType::kIconSet}},
          {{&vector_icons::kPageInsightsIcon},
           {"internal-icons:page_insights", IconType::kIconSet}},
          {{&vector_icons::kGoogleGLogoIcon},
           {"internal-icons:google_g_logo", IconType::kIconSet}},
          {{&vector_icons::kGoogleGLogoMonochromeIcon},
           {"internal-icons:google_g_logo_monochrome", IconType::kIconSet}},
#endif

      });
  return *table;
}

// Return true if `a` and `b` would appear identical at `scale_factor` scale
// factor. Attempts to use cheaper comparison methods first, but will fall back
// to building representations at `scale_factor` scale factor and doing
// byte-by-byte comparisons of underlying memory, so only use if failing to
// compare would result in building representations at `scale_factor` scale
// factor.
bool AreImageModelsEqual(const ui::ImageModel& a,
                         const ui::ImageModel& b,
                         float scale_factor) {
  if (a == b) {
    return true;
  }
  if (a.IsImage() && b.IsImage()) {
    gfx::Image img_a = a.GetImage();
    gfx::Image img_b = b.GetImage();
    if (img_a == img_b) {
      return true;
    }
    if (img_a.IsEmpty() || img_b.IsEmpty()) {
      return img_a.IsEmpty() == img_b.IsEmpty();
    }
    if (img_a.HasRepresentation(gfx::Image::kImageRepSkia) &&
        img_b.HasRepresentation(gfx::Image::kImageRepSkia)) {
      const gfx::ImageSkia* skia_a = img_a.ToImageSkia();
      const gfx::ImageSkia* skia_b = img_b.ToImageSkia();
      if (!skia_a || !skia_b) {
        return !skia_a && !skia_b;
      }
      if (skia_a->BackedBySameObjectAs(*skia_b)) {
        return true;
      }
      if (skia_a->isNull() || skia_b->isNull()) {
        return skia_a->isNull() == skia_b->isNull();
      }
      const gfx::ImageSkiaRep& rep_a = skia_a->GetRepresentation(scale_factor);
      const gfx::ImageSkiaRep& rep_b = skia_b->GetRepresentation(scale_factor);
      if (rep_a.is_null() || rep_b.is_null()) {
        return rep_a.is_null() == rep_b.is_null();
      }
      return gfx::BitmapsAreEqual(rep_a.GetBitmap(), rep_b.GetBitmap());
    }
  }
  return false;
}

}  // namespace

class IconTable::ProviderImpl : public toolbar_ui_api::IconHandle::Provider {
 public:
  // If `need_rasterize` is true, `image_model` will be used for rendering;
  // otherwise the provided value of `name_or_url` will be used.
  // The image model is also used for reuse checks.
  ProviderImpl(IconTable* icon_table,
               toolbar_ui_api::IconHandleId handle_id,
               bool need_rasterize,
               std::string name_or_url,
               IconType icon_type,
               std::optional<ui::ImageModel> image_model)
      : icon_table_(icon_table),
        handle_id_(handle_id),
        need_rasterize_(need_rasterize),
        name_or_url_(std::move(name_or_url)),
        icon_type_(icon_type),
        image_model_(image_model) {
    if (need_rasterize) {
      DCHECK(image_model_.has_value());
    }
  }

  toolbar_ui_api::IconHandleId HandleId() override { return handle_id_; }

  void Detach() { icon_table_ = nullptr; }

  toolbar_ui_api::mojom::IconUpdatePtr ToMojom(float scale_factor) {
    std::optional<SkColor> color;
    if (need_rasterize_) {
      // The downside of lazy rasterization like this is that a lot may
      // happen at once; but it will also not be done until it's needed and
      // it triggers scale factor changes transparently.
      if (rasterized_scale_ != scale_factor) {
        name_or_url_ = webui::EncodePNGAndMakeDataURI(
            image_model_->Rasterize(icon_table_->delegate_->GetColorProvider()),
            scale_factor);
        rasterized_scale_ = scale_factor;
      }
    } else if (image_model_ && image_model_->IsVectorIcon()) {
      ui::ColorVariant color_variant = image_model_->GetVectorIcon().color();
      color = color_variant.ResolveToSkColor(
          icon_table_->delegate_->GetColorProvider());
    }
    return toolbar_ui_api::mojom::IconUpdate::New(
        handle_id_.value(), name_or_url_, icon_type_, color);
  }

  const std::optional<ui::ImageModel>& MaybeImageModel() {
    return image_model_;
  }

  void ForceRerasterize() { rasterized_scale_.reset(); }

 private:
  ~ProviderImpl() override {
    if (icon_table_) {
      icon_table_->UnregisterIcon(handle_id_);
    }
  }

  raw_ptr<IconTable> icon_table_;
  const toolbar_ui_api::IconHandleId handle_id_;
  const bool need_rasterize_;
  std::string name_or_url_;
  const IconType icon_type_;

  std::optional<ui::ImageModel> image_model_;
  // Set if `image_model_` got rendered to `name_or_url_`.
  std::optional<float> rasterized_scale_;
};

class IconTable::IconTableFetcherImpl
    : public toolbar_ui_api::IconTableFetcher {
 public:
  explicit IconTableFetcherImpl(base::WeakPtr<IconTable> icon_table)
      : icon_table_(icon_table) {}

  std::vector<toolbar_ui_api::mojom::IconUpdatePtr> GetFullState() override {
    if (!icon_table_) {
      return {};
    }
    return icon_table_->GetFullState();
  }

  // Gets changes since the last time TakePendingUpdates() was called.
  std::vector<toolbar_ui_api::mojom::IconUpdatePtr> TakePendingUpdates()
      override {
    if (!icon_table_) {
      return {};
    }
    return icon_table_->TakePendingUpdates();
  }

 private:
  base::WeakPtr<IconTable> icon_table_;
};

IconTable::IconTable(Delegate* delegate) : delegate_(delegate) {}

// static
std::optional<std::string_view> IconTable::GetKnownIconsetName(
    const gfx::VectorIcon& icon) {
  const auto& known_icons = KnownIcons();
  auto it = known_icons.find(&icon);
  if (it == known_icons.end() || it->second.type != IconType::kIconSet) {
    return std::nullopt;
  }
  return it->second.name_or_url;
}

IconTable::~IconTable() {
  for (auto& kv : registered_icons_) {
    kv.second->Detach();
  }
  registered_icons_.clear();
}

std::optional<toolbar_ui_api::IconHandle> IconTable::RegisterVectorIcon(
    const gfx::VectorIcon& icon,
    std::optional<ui::ImageModel> model_info) {
  const auto& known_icons = KnownIcons();
  auto it = known_icons.find(&icon);
  if (it == known_icons.end()) {
    return &icon == &gfx::VectorIcon::EmptyIcon()
               ? std::optional(toolbar_ui_api::IconHandle())
               : std::nullopt;
  }

  return AddRegistration(/*need_rasterize=*/false,
                         std::string(it->second.name_or_url), it->second.type,
                         std::move(model_info));
}

toolbar_ui_api::IconHandle IconTable::RegisterImageModel(ui::ImageModel icon) {
  if (icon.IsEmpty()) {
    return toolbar_ui_api::IconHandle();
  }

  if (icon.IsVectorIcon()) {
    const auto& vector_icon_model = icon.GetVectorIcon();
    if (vector_icon_model.vector_icon() && !vector_icon_model.badge_icon()) {
      const gfx::VectorIcon& vector_icon = *vector_icon_model.vector_icon();
      std::optional<toolbar_ui_api::IconHandle> maybe_icon =
          RegisterVectorIcon(vector_icon, icon);
      if (maybe_icon.has_value()) {
        return *maybe_icon;
      } else {
        // If this hit, please add a WebUI version of the icon
        // (via iconset or SVG to chrome/browser/resources/webui_toolbar/ if
        // it's not already there, and add a mapping above in KnownIcons().
        // TODO(crbug.com/511760342): probably want to DWoC here when more
        // mature.
        DCHECK(permit_fallback_vector_rasterization_for_testing_)
            << "Don't know how to map:"
            << (vector_icon.name ? std::string_view(vector_icon.name)
                                 : std::string_view("(null name)"));
      }
    }
  }

  if (std::optional<std::string_view> url = GetKnownResourceImageUrl(icon)) {
    // Keep the image model around for reuse checks.
    return AddRegistration(/*need_rasterize=*/false, std::string(*url),
                           IconType::kFullColorUrl, std::move(icon));
  }

  return AddRegistration(/*need_rasterize=*/true,
                         /*name_or_url=*/std::string(),
                         /* Will generate a URL to full-color PNG */
                         IconType::kFullColorUrl, std::move(icon));
}

toolbar_ui_api::IconHandle IconTable::RegisterImageModelTryReuse(
    ui::ImageModel icon,
    toolbar_ui_api::IconHandle previous_handle) {
  if (!previous_handle.is_null()) {
    toolbar_ui_api::IconHandleId handle_id = previous_handle.HandleId();
    if (auto it = registered_icons_.find(handle_id);
        it != registered_icons_.end()) {
      const auto& maybe_existing = it->second->MaybeImageModel();
      if (maybe_existing.has_value() &&
          AreImageModelsEqual(*maybe_existing, icon,
                              delegate_->GetScaleFactor())) {
        return previous_handle;
      }
    }
  }
  return RegisterImageModel(std::move(icon));
}

toolbar_ui_api::IconHandle IconTable::RegisterColorUrl(std::string_view url) {
  return AddRegistration(/*need_rasterize=*/false,
                         /*name_or_url=*/std::string(url),
                         IconType::kFullColorUrl,
                         /*image_model=*/std::nullopt);
}

std::unique_ptr<toolbar_ui_api::IconTableFetcher>
IconTable::MakeIconTableFetcher() {
  return std::make_unique<IconTableFetcherImpl>(weak_ptr_factory_.GetWeakPtr());
}

std::vector<toolbar_ui_api::mojom::IconUpdatePtr> IconTable::GetFullState() {
  float scale_factor = delegate_->GetScaleFactor();
  std::vector<toolbar_ui_api::mojom::IconUpdatePtr> icons;
  icons.reserve(registered_icons_.size());
  for (const auto& kv : registered_icons_) {
    icons.push_back(kv.second->ToMojom(scale_factor));
  }
  return icons;
}

std::vector<toolbar_ui_api::mojom::IconUpdatePtr>
IconTable::TakePendingUpdates() {
  float scale_factor = delegate_->GetScaleFactor();
  std::vector<toolbar_ui_api::mojom::IconUpdatePtr> updates;
  updates.reserve(pending_updates_.size());
  for (auto id : pending_updates_) {
    if (auto it = registered_icons_.find(id); it != registered_icons_.end()) {
      updates.push_back(it->second->ToMojom(scale_factor));
    } else {
      // The icon got deleted on the C++ end since last update; let the JS end
      // know it can free up memory, too.
      updates.push_back(toolbar_ui_api::mojom::IconUpdate::New(
          id.value(), std::nullopt, IconType::kMaskUrl,
          /*color=*/std::nullopt));
    }
  }

  if (scale_factor != scale_factor_of_last_update_) {
    for (auto id : possibly_scale_dependent_) {
      if (pending_updates_.find(id) != pending_updates_.end()) {
        continue;
      }
      auto it = registered_icons_.find(id);
      CHECK(it != registered_icons_.end());
      updates.push_back(it->second->ToMojom(scale_factor));
    }
  }
  scale_factor_of_last_update_ = scale_factor;

  pending_updates_.clear();
  return updates;
}

bool IconTable::HasPendingUpdates() const {
  return !pending_updates_.empty() ||
         (!possibly_scale_dependent_.empty() &&
          delegate_->GetScaleFactor() != scale_factor_of_last_update_);
}

void IconTable::OnThemeChanged() {
  // In the rare event of a theme change, update all icons as their colors
  // likely changed.
  for (auto& kv : registered_icons_) {
    kv.second->ForceRerasterize();
    pending_updates_.insert(kv.first);
  }
}

toolbar_ui_api::IconHandle IconTable::AddRegistration(
    bool need_rasterize,
    std::string name_or_url,
    IconType icon_type,
    std::optional<ui::ImageModel> image_model) {
  auto handle_id = next_id_.GenerateNextId();
  DCHECK(handle_id.value() != toolbar_ui_api::kNullIconHandleId);
  auto provider_impl = base::MakeRefCounted<ProviderImpl>(
      this, handle_id, need_rasterize, std::move(name_or_url), icon_type,
      std::move(image_model));
  registered_icons_.insert(std::pair(handle_id, provider_impl.get()));
  pending_updates_.insert(handle_id);
  if (need_rasterize) {
    possibly_scale_dependent_.insert(handle_id);
  }

  return toolbar_ui_api::IconHandle(std::move(provider_impl));
}

void IconTable::UnregisterIcon(toolbar_ui_api::IconHandleId handle_id) {
  DCHECK(handle_id.value() != toolbar_ui_api::kNullIconHandleId);
  pending_updates_.insert(handle_id);
  registered_icons_.erase(handle_id);
  possibly_scale_dependent_.erase(handle_id);
}

}  // namespace webui_toolbar
