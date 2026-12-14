// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.feature_engagement;

import org.chromium.build.annotations.NullMarked;

/** EventConstants contains the String name of all in-product help events. */
@NullMarked
public final class EventConstants {
    // EVENT_CONSTANTS_JAVA_CLASS_START
    /** The user tapped the avatar of the Account settings to change it. */
    public static final String ACCOUNT_SETTINGS_AVATAR_CUSTOMIZATION_USED =
            "account_settings_avatar_customization_used";

    /** AdaptiveButtonInTopToolbarCustomization add to bookmarks events. */
    public static final String ADAPTIVE_TOOLBAR_CUSTOMIZATION_ADD_TO_BOOKMARKS_OPENED =
            "adaptive_toolbar_customization_add_to_bookmarks_opened";

    public static final String ADAPTIVE_TOOLBAR_CUSTOMIZATION_GLIC_CLICKED =
            "adaptive_toolbar_customization_glic_clicked";

    /** AdaptiveButtonInTopToolbarCustomization new tab events. */
    public static final String ADAPTIVE_TOOLBAR_CUSTOMIZATION_NEW_TAB_OPENED =
            "adaptive_toolbar_customization_new_tab_opened";

    /** AdaptiveButtonInTopToolbarCustomization open in browser events. */
    public static final String ADAPTIVE_TOOLBAR_CUSTOMIZATION_OPEN_IN_BROWSER_OPENED =
            "adaptive_toolbar_customization_open_in_browser_opened";

    /** AdaptiveButtonInTopToolbarCustomization read aloud events. */
    public static final String ADAPTIVE_TOOLBAR_CUSTOMIZATION_READ_ALOUD_CLICKED =
            "adaptive_toolbar_customization_read_aloud_clicked";

    /** AdaptiveButtonInTopToolbarCustomization share events. */
    public static final String ADAPTIVE_TOOLBAR_CUSTOMIZATION_SHARE_OPENED =
            "adaptive_toolbar_customization_share_opened";

    /** AdaptiveButtonInTopToolbarCustomization translate events. */
    public static final String ADAPTIVE_TOOLBAR_CUSTOMIZATION_TRANSLATE_OPENED =
            "adaptive_toolbar_customization_translate_opened";

    /** AdaptiveButtonInTopToolbarCustomization voice search events. */
    public static final String ADAPTIVE_TOOLBAR_CUSTOMIZATION_VOICE_SEARCH_OPENED =
            "adaptive_toolbar_customization_voice_search_opened";

    public static final String ADAPTIVE_TOOLBAR_GLIC_IPH_TRIGGER =
            "adaptive_toolbar_glic_iph_trigger";

    public static final String ADAPTIVE_TOOLBAR_PAGE_SUMMARY_PDF_USED =
            "adaptive_toolbar_page_summary_pdf_used";

    public static final String ADAPTIVE_TOOLBAR_PAGE_SUMMARY_WEB_USED =
            "adaptive_toolbar_page_summary_web_used";

    /** The bottom bar education flow showed the Gemini onboarding bubble or Gemini tooltip. */
    public static final String ANDROID_BOTTOM_BAR_EDUCATION_GLIC_SHOWN =
            "android_bottom_bar_education_glic_shown";

    /** The user accepted the bottom bar opt-in dialog. */
    public static final String ANDROID_BOTTOM_BAR_EDUCATION_OPT_IN_ACCEPTED =
            "android_bottom_bar_education_opt_in_accepted";

    /** The user accepted ("Got it" / "Try it now") the bottom bar education onboarding flow. */
    public static final String ANDROID_BOTTOM_BAR_EDUCATION_USED =
            "android_bottom_bar_education_used";

    /** A generic event that any startup promo should notify when it is shown. */
    public static final String ANDROID_STARTUP_PROMO_SHOWN = "android_startup_promo_shown";

    /** The user switched to Vertical Tabs. */
    public static final String ANDROID_VERTICAL_TABS_PROMO_USED =
            "android_vertical_tabs_promo_used";

    /** Read later related events. */
    public static final String APP_MENU_BOOKMARK_STAR_ICON_PRESSED =
            "app_menu_bookmark_star_icon_pressed";

    /** An app menu desktop site exception addition event. */
    public static final String APP_MENU_DESKTOP_SITE_EXCEPTION_ADDED =
            "app_menu_desktop_site_exception_added";

    /** Open new incognito tab from app menu. */
    public static final String APP_MENU_NEW_INCOGNITO_TAB_CLICKED =
            "app_menu_new_incognito_tab_clicked";

    /** An app menu pdf page download event. */
    public static final String APP_MENU_PDF_PAGE_DOWNLOADED = "app_menu_pdf_page_downloaded";

    /** AutoDark disabled from app menu events. */
    public static final String AUTO_DARK_DISABLED_IN_APP_MENU = "auto_dark_disabled_in_app_menu";

    /** AutoDark theme settings opened while feature enabled. */
    public static final String AUTO_DARK_SETTINGS_OPENED = "auto_dark_settings_opened";

    /** Trigger event for the blue bubble IPH cooldown group. */
    public static final String BLUE_BUBBLE_COOLDOWN_GROUP_TRIGGER =
            "blue_bubble_cooldown_group_trigger";

    /** User has activated menu allowing them to move the toolbar to the bottom of the screen. */
    public static final String BOTTOM_TOOLBAR_MENU_TRIGGERED = "bottom_toolbar_menu_triggered";

    /** The user clicked the history item on the menu in the custom tab toolbar. */
    public static final String CCT_HISTORY_MENU_ITEM_CLICKED = "cct_history_menu_item_clicked";

    /** The user clicked the minimize button on the toolbar. */
    public static final String CCT_MINIMIZE_BUTTON_CLICKED = "cct_minimize_button_clicked";

    /** Desktop site default-on message gesture event. */
    public static final String DESKTOP_SITE_DEFAULT_ON_GESTURE = "desktop_site_default_on_gesture";

    /** Desktop site default-on message primary action event. */
    public static final String DESKTOP_SITE_DEFAULT_ON_PRIMARY_ACTION =
            "desktop_site_default_on_primary_action";

    /** Desktop site settings page opened. */
    public static final String DESKTOP_SITE_SETTINGS_PAGE_OPENED =
            "desktop_site_settings_page_opened";

    /** The download has completed successfully. */
    public static final String DOWNLOAD_COMPLETED = "download_completed";

    /** The download home was opened by the user (from toolbar menu or notifications). */
    public static final String DOWNLOAD_HOME_OPENED = "download_home_opened";

    /** The user has started downloading a page. */
    public static final String DOWNLOAD_PAGE_STARTED = "download_page_started";

    /** User has used Ephemeral Tab i.e. opened and browsed the content. */
    public static final String EPHEMERAL_TAB_USED = "ephemeral_tab_used";

    /** The user clicked on the extensions menu button in the toolbar. */
    public static final String EXTENSIONS_MENU_BUTTON_CLICKED = "extensions_menu_button_clicked";

    /** The user clicked on the extensions row in the Chrome app menu button. */
    public static final String EXTENSIONS_ROW_IN_APP_MENU_CLICKED =
            "extensions_row_in_app_menu_clicked";

    /** The feed swipe refresh event. */
    public static final String FEED_SWIPE_REFRESHED = "feed_swipe_refresh_shown";

    public static final String FOREGROUND_SESSION_DESTROYED = "foreground_session_destroyed";

    /** Fusebox attachment popup was toggled open by the user. */
    public static final String FUSEBOX_ATTACHMENT_POPUP_USED = "fusebox_attachment_popup_used";

    /** A tab was attached from the Fusebox Tab Picker. */
    public static final String FUSEBOX_TAB_PICKER_TAB_ATTACHED = "fusebox_tab_picker_tab_attached";

    /** Glic on Android used by the user. */
    public static final String GLIC_ANDROID_USED = "glic_android_used";

    /** The user clicked the search button on the history toolbar. */
    public static final String HISTORY_TOOLBAR_SEARCH_MENU_ITEM_CLICKED =
            "history_toolbar_search_menu_item_clicked";

    /** The homepage button in the toolbar was clicked. */
    public static final String HOMEPAGE_BUTTON_CLICKED = "homepage_button_clicked";

    /** The pinned homepage tile in MV tiles was clicked. */
    public static final String HOMEPAGE_TILE_CLICKED = "homepage_tile_clicked";

    /** The user tapped the Incognito indicator. */
    public static final String INCOGNITO_INDICATOR_CLOSE_ALL_WINDOWS_USED =
            "incognito_indicator_close_all_windows_used";

    /** 'Manage windows' menu for multi-instance support feature was tapped. */
    public static final String INSTANCE_SWITCHER_IPH_USED = "instance_switcher_iph_used";

    /** Trigger event for the interruptive IPH cooldown group. */
    public static final String INTERRUPTIVE_IPH_COOLDOWN_GROUP_TRIGGER =
            "interruptive_iph_cooldown_group_trigger";

    /** Shared Highlighting button event */
    public static final String IPH_SHARED_HIGHLIGHTING_USED = "iph_shared_highlighting_used";

    /** The keyboard accessory was used to fill account name and email data into a form. */
    public static final String KEYBOARD_ACCESSORY_ACCOUNT_NAME_EMAIL_AUTOFILLED =
            "account_name_email_create_suggestion_feature_used";

    /** The keyboard accessory Autofill AI SPII disclaimer was used. */
    public static final String KEYBOARD_ACCESSORY_AUTOFILL_AI_SPII_DISCLAIMER_USED =
            "autofill_ai_spii_disclaimer_used";

    /** The keyboard accessory was used to fill autofill valuables data into a form. */
    public static final String KEYBOARD_ACCESSORY_AUTOFILL_AI_VALUABLES_AUTOFILLED =
            "autofill_ai_valuables_feature_used";

    /** The keyboard accessory was used to fill home and work address data into a form. */
    public static final String KEYBOARD_ACCESSORY_HOME_AND_WORK_ADDRESS_AUTOFILLED =
            "home_work_address_create_suggestion_feature_used";

    /** The keyboard accessory was used to fill loyalty card info into a form. */
    public static final String KEYBOARD_ACCESSORY_LOYALTY_CARDS_AUTOFILLED =
            "keyboard_accessory_loyalty_cards_autofilled";

    /** The keyboard accessory was used to fill payment data into a form. */
    public static final String KEYBOARD_ACCESSORY_PAYMENT_AUTOFILLED =
            "autofill_virtual_card_suggestion_accepted";

    /** The keyboard accessory was used to fill card info retrieval data into a form. */
    public static final String KEYBOARD_ACCESSORY_PAYMENT_CARD_INFO_RETRIEVAL_AUTOFILLED =
            "autofill_card_info_retrieval_suggestion_accepted";

    /** Voice search button click on NTP. */
    public static final String NTP_VOICE_SEARCH_BUTTON_CLICKED = "ntp_voice_search_button_clicked";

    /** PageInfo events. */
    public static final String PAGE_INFO_OPENED = "page_info_opened";

    /** PageInfoStoreInfo events. */
    public static final String PAGE_INFO_STORE_INFO_ROW_CLICKED =
            "page_info_store_info_row_clicked";

    /** PageZoom events. */
    public static final String PAGE_ZOOM_OPENED = "page_zoom_opened";

    /** The partner homepage was pressed. */
    public static final String PARTNER_HOME_PAGE_BUTTON_PRESSED =
            "partner_home_page_button_pressed";

    /** Permission events. */
    public static final String PERMISSION_REQUEST_SHOWN = "permission_request_shown";

    /** PWA install events. */
    public static final String PWA_INSTALL_MENU_SELECTED = "pwa_install_menu_clicked";

    public static final String READ_LATER_ARTICLE_SAVED = "read_later_article_saved";

    public static final String READ_LATER_BOOKMARK_FOLDER_OPENED =
            "read_later_bookmark_folder_opened";

    /**
     * The user selected the 'Recent tabs' app menu option, with at least one closed window in
     * persistence.
     */
    public static final String RECENT_TABS_USED_WITH_CLOSED_WINDOWS =
            "recent_tabs_used_with_closed_windows";

    /** The request desktop site window setting IPH was shown. */
    public static final String REQUEST_DESKTOP_SITE_WINDOW_SETTING_IPH_SHOWN =
            "request_desktop_site_window_setting_iph_shown";

    /** Restore tabs related events. */
    public static final String RESTORE_TABS_ON_FIRST_RUN_SHOW_PROMO =
            "restore_tabs_on_first_run_show_promo";

    public static final String RESTORE_TABS_PROMO_USED = "restore_tabs_promo_used";

    /** The user clicked on the Sent Tab to Self entry point in the omnibox long-press menu. */
    public static final String SEND_TAB_TO_SELF_OMNIBOX_USED = "send_tab_to_self_omnibox_used";

    /** Appearance settings page opened. */
    public static final String SETTINGS_APPEARANCE_OPENED = "settings_appearance_opened";

    /** On startup settings page opened. */
    public static final String SETTINGS_ON_STARTUP_OPENED = "settings_on_startup_opened";

    /** Screenshot events */
    public static final String SHARE_SCREENSHOT_SELECTED = "share_screenshot_clicked";

    /** The option to track the price of a product was selected from the main menu. */
    public static final String SHOPPING_LIST_PRICE_TRACK_FROM_MENU =
            "shopping_list_track_price_from_menu";

    /** The option to track the price of a product was selected from the toolbar button. */
    public static final String SHOPPING_LIST_PRICE_TRACK_FROM_TOOLBAR =
            "shopping_list_track_price_from_toolbar";

    /** The user clicked the site controls item in the app menu. */
    public static final String SITE_CONTROLS_MENU_ITEM_CLICKED = "site_controls_menu_item_clicked";

    /** Reengagement events. */
    public static final String STARTED_FROM_MAIN_INTENT = "started_from_main_intent";

    /** Swipe on left edge for navigation used. */
    public static final String SWIPE_ON_LEFT_EDGE_FOR_NAVIGATION_USED =
            "swipe_on_left_edge_for_navigation_used";

    /** User has finished drop-to-merge to create a group. */
    public static final String TAB_DRAG_AND_DROP_TO_GROUP = "tab_drag_and_drop_to_group";

    /** Description text for tab group sync functionality in the tab group creation dialog. */
    public static final String TAB_GROUP_CREATION_DIALOG_SHOWN = "tab_group_creation_dialog_shown";

    /** The user opened the 'Tab groups' submenu in the app menu. */
    public static final String TAB_GROUP_SYNC_APP_MENU_OPENED = "tab_group_sync_app_menu_opened";

    public static final String TAB_SWITCHER_BUTTON_CLICKED = "tab_switcher_button_clicked";

    public static final String TAB_SWITCHER_BUTTON_LONG_CLICKED =
            "tab_switcher_button_long_clicked";

    public static final String THREE_DOT_MENU_BACK_BUTTON_CLICKED =
            "three_dot_menu_back_button_clicked";

    /** The `Translate` app menu button was clicked. */
    public static final String TRANSLATE_MENU_BUTTON_CLICKED = "translate_menu_button_clicked";

    /** The page load has failed and user has landed on an offline dino page. */
    public static final String USER_HAS_SEEN_DINO = "user_has_seen_dino";

    /**
     * User performed a web search for a query by choosing the Web Search option on the popup menu.
     */
    public static final String WEB_SEARCH_PERFORMED = "web_search_performed";

    // EVENT_CONSTANTS_JAVA_CLASS_END

    /** Do not instantiate. */
    private EventConstants() {}
}
