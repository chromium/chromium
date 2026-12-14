// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.feature_engagement;

import androidx.annotation.StringDef;

import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * FeatureConstants contains the String name of all base::Feature in-product help features declared
 * in //components/feature_engagement/public/feature_constants.h.
 */
@StringDef({
    // FEATURE_CONSTANTS_JAVA_STRING_DEF_START
    // keep-sorted start
    FeatureConstants.ACCOUNT_SETTINGS_AVATAR_CUSTOMIZATION,
    FeatureConstants.ACCOUNT_SETTINGS_HISTORY_SYNC,
    FeatureConstants.ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_ADD_TO_BOOKMARKS_FEATURE,
    FeatureConstants.ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_NEW_TAB_FEATURE,
    FeatureConstants.ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_OPEN_IN_BROWSER_FEATURE,
    FeatureConstants.ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_READ_ALOUD_FEATURE,
    FeatureConstants.ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_SHARE_FEATURE,
    FeatureConstants.ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_TRANSLATE_FEATURE,
    FeatureConstants.ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_VOICE_SEARCH_FEATURE,
    FeatureConstants.ADAPTIVE_BUTTON_PIN_GLIC_TOOLBAR_BUTTON_FEATURE,
    FeatureConstants.AIM_ACTIVATION_HINT,
    FeatureConstants.ANDROID_BOTTOM_BAR_ADDRESS_BAR,
    FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION,
    FeatureConstants.ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS,
    FeatureConstants.ANDROID_BOTTOM_BAR_GLIC_STANDALONE,
    FeatureConstants.ANDROID_TAB_DECLUTTER_FEATURE,
    FeatureConstants.ANDROID_TIPS_OPT_IN_PROMO_FEATURE,
    FeatureConstants.ANDROID_VERTICAL_TABS_NEW_LABEL,
    FeatureConstants.ANDROID_VERTICAL_TABS_PROMO_FEATURE,
    FeatureConstants.APP_LANGUAGE_PROMO_FEATURE,
    FeatureConstants.APP_RATING_PROMPT_FEATURE,
    FeatureConstants.APP_SPECIFIC_HISTORY_FEATURE,
    FeatureConstants.ARCHIVED_TABS_AUTO_DELETE_PROMO_FEATURE,
    FeatureConstants.AUTO_DARK_OPT_OUT_FEATURE,
    FeatureConstants.AUTO_DARK_USER_EDUCATION_MESSAGE_FEATURE,
    FeatureConstants.AUTO_DARK_USER_EDUCATION_MESSAGE_OPT_IN_FEATURE,
    FeatureConstants.BLUE_BUBBLE_COOLDOWN_GROUP,
    FeatureConstants.BOOKMARK_BAR_VISIBILITY_FEATURE,
    FeatureConstants.BOTTOM_TOOLBAR_FEATURE,
    FeatureConstants.CCT_HISTORY_FEATURE,
    FeatureConstants.CCT_MINIMIZED_FEATURE,
    FeatureConstants.CHROME_HOME_EXPAND_FEATURE,
    FeatureConstants.CHROME_HOME_PULL_TO_REFRESH_FEATURE,
    FeatureConstants.CHROME_REENGAGEMENT_NOTIFICATION_1_FEATURE,
    FeatureConstants.CHROME_REENGAGEMENT_NOTIFICATION_2_FEATURE,
    FeatureConstants.CHROME_REENGAGEMENT_NOTIFICATION_3_FEATURE,
    FeatureConstants.CONTEXTUAL_PAGE_ACTIONS_ACTION_CHIP,
    FeatureConstants.CONTEXTUAL_PAGE_ACTIONS_QUIET_VARIANT,
    FeatureConstants.DATA_SAVER_DETAIL_FEATURE,
    FeatureConstants.DATA_SAVER_MILESTONE_PROMO_FEATURE,
    FeatureConstants.DATA_SAVER_PREVIEW_FEATURE,
    FeatureConstants.DEFAULT_BROWSER_PROMO_MAGIC_STACK,
    FeatureConstants.DEFAULT_BROWSER_PROMO_MESSAGES,
    FeatureConstants.DEFAULT_BROWSER_PROMO_SETTING_CARD,
    FeatureConstants.DOWNLOAD_HOME_FEATURE,
    FeatureConstants.DOWNLOAD_INDICATOR_FEATURE,
    FeatureConstants.DOWNLOAD_INFOBAR_DOWNLOADS_ARE_FASTER_FEATURE,
    FeatureConstants.DOWNLOAD_INFOBAR_DOWNLOAD_CONTINUING_FEATURE,
    FeatureConstants.DOWNLOAD_PAGE_FEATURE,
    FeatureConstants.DOWNLOAD_PAGE_SCREENSHOT_FEATURE,
    FeatureConstants.DOWNLOAD_SETTINGS_FEATURE,
    FeatureConstants.FEED_CARD_MENU_FEATURE,
    FeatureConstants.FEED_HEADER_MENU_FEATURE,
    FeatureConstants.FEED_SWIPE_REFRESH_FEATURE,
    FeatureConstants.FULLSCREEN_SIGNIN_PROMO_FEATURE,
    FeatureConstants.FUSEBOX_ATTACHMENT_FEATURE,
    FeatureConstants.FUSEBOX_PLUS_BUTTON_HINT_FEATURE,
    FeatureConstants.GENERIC_ALWAYS_TRIGGER_HELP_UI_FEATURE,
    FeatureConstants.GESTURE_USER_EDUCATION,
    FeatureConstants.GLIC_PROMO_ANDROID_FEATURE,
    FeatureConstants.INSTANCE_SWITCHER,
    FeatureConstants.INTERRUPTIVE_IPH_COOLDOWN_GROUP,
    FeatureConstants.IPH_EXTENSIONS_MANAGE_APP_MENU_FEATURE,
    FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL,
    FeatureConstants.IPH_EXTENSIONS_MANAGE_TOOLBAR_FEATURE,
    FeatureConstants.IPH_EXTENSIONS_PINNED_BY_DEFAULT_FEATURE,
    FeatureConstants.IPH_INCOGNITO_INDICATOR_CLOSE_ALL_WINDOWS,
    FeatureConstants.IPH_MIC_TOOLBAR_FEATURE,
    FeatureConstants.IPH_PDF_PAGE_DOWNLOAD,
    FeatureConstants.IPH_SHARE_SCREENSHOT_FEATURE,
    FeatureConstants.IPH_TAB_SWITCHER_XR,
    FeatureConstants.IPH_TAB_TEARING_XR,
    FeatureConstants.IPH_TOUCH_TO_SEARCH_CALLOUT,
    FeatureConstants.KEYBOARD_ACCESSORY_ACCOUNT_NAME_EMAIL_SUGGESTION_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_AUTOFILL_AI_SPII_DISCLAIMER_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_AUTOFILL_AI_VALUABLES_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_ENABLE_LOYALTY_CARDS_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_EXTERNAL_ACCOUNT_PROFILE_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_HOME_WORK_PROFILE_SUGGESTION_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_PAYMENT_CARD_INFO_RETRIEVAL_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_PAYMENT_OFFER_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_PAYMENT_VIRTUAL_CARD_DISABLED_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_PAYMENT_VIRTUAL_CARD_FEATURE,
    FeatureConstants.KEYBOARD_ACCESSORY_VIRTUAL_CARD_CVC_FILL_FEATURE,
    FeatureConstants.MENU_ADD_TO_GROUP,
    FeatureConstants.MOST_VISITED_TILES_CUSTOMIZATION_PIN,
    FeatureConstants.NEW_TAB_PAGE_THEME_CUSTOMIZATION_FEATURE,
    FeatureConstants.NEW_TAB_PAGE_THEME_CUSTOMIZATION_MAGIC_STACK_FEATURE,
    FeatureConstants.NOTIFICATION_PERMISSION_PROMO_FEATURE,
    FeatureConstants.NTP_FUSEBOX_ANIMATION_FEATURE,
    FeatureConstants.ON_STARTUP_SETTINGS_NEW_LABEL,
    FeatureConstants.PAGE_INFO_FEATURE,
    FeatureConstants.PAGE_INFO_STORE_INFO_FEATURE,
    FeatureConstants.PAGE_SUMMARY_PDF_MENU_FEATURE,
    FeatureConstants.PAGE_SUMMARY_WEB_MENU_FEATURE,
    FeatureConstants.PAGE_ZOOM_FEATURE,
    FeatureConstants.PREVIEWS_OMNIBOX_UI_FEATURE,
    FeatureConstants.READER_MODE_DISTILL_IN_APP_FEATURE,
    FeatureConstants.READ_ALOUD_APP_MENU_FEATURE,
    FeatureConstants.READ_ALOUD_EXPANDED_PLAYER_FEATURE,
    FeatureConstants.READ_ALOUD_PLAYBACK_MODE_FEATURE,
    FeatureConstants.READ_LATER_APP_MENU_BOOKMARKS_FEATURE,
    FeatureConstants.READ_LATER_APP_MENU_BOOKMARK_THIS_PAGE_FEATURE,
    FeatureConstants.READ_LATER_BOTTOM_SHEET_FEATURE,
    FeatureConstants.REQUEST_DESKTOP_SITE_DEFAULT_ON_FEATURE,
    FeatureConstants.REQUEST_DESKTOP_SITE_EXCEPTIONS_GENERIC_FEATURE,
    FeatureConstants.REQUEST_DESKTOP_SITE_WINDOW_SETTING_FEATURE,
    FeatureConstants.RESTORE_TABS_ON_FRE_FEATURE,
    FeatureConstants.SEARCH_ENGINE_CHOICE_PROMO_FEATURE,
    FeatureConstants.SEND_TAB_TO_SELF_OMNIBOX,
    FeatureConstants.SHARED_HIGHLIGHTING_BUILDER_FEATURE,
    FeatureConstants.SHARED_HIGHLIGHTING_RECEIVER_FEATURE,
    FeatureConstants.SHARING_HUB_WEBNOTES_STYLIZE_FEATURE,
    FeatureConstants.SHOPPING_LIST_MENU_ITEM_FEATURE,
    FeatureConstants.SITE_CONTROLS_FEATURE,
    FeatureConstants.TAB_GROUPS_DRAG_AND_DROP_FEATURE,
    FeatureConstants.TAB_GROUPS_REMOTE_GROUP,
    FeatureConstants.TAB_GROUPS_SURFACE,
    FeatureConstants.TAB_GROUPS_SURFACE_ON_HIDE,
    FeatureConstants.TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE,
    FeatureConstants.TAB_GROUP_SHARE_NOTICE_FEATURE,
    FeatureConstants.TAB_GROUP_SHARE_NOTIFICATION_BUBBLE_ON_STRIP_FEATURE,
    FeatureConstants.TAB_GROUP_SHARE_UPDATE_FEATURE,
    FeatureConstants.TAB_GROUP_SHARE_VERSION_UPDATE_FEATURE,
    FeatureConstants.TAB_GROUP_SYNC_APP_MENU_FEATURE,
    FeatureConstants.TAB_GROUP_SYNC_ON_STRIP_FEATURE,
    FeatureConstants.TAB_PICKER_SELECT_TABS_FEATURE,
    FeatureConstants.TAB_SWITCHER_ADD_TO_GROUP,
    FeatureConstants.TAB_SWITCHER_BUTTON_FEATURE,
    FeatureConstants.TAB_SWITCHER_BUTTON_SWITCH_INCOGNITO,
    FeatureConstants.THREE_DOT_MENU_BACK_BUTTON,
    FeatureConstants.TRANSLATE_MENU_BUTTON_FEATURE
    // keep-sorted end
    // FEATURE_CONSTANTS_JAVA_STRING_DEF_END
})
@Retention(RetentionPolicy.SOURCE)
@NullMarked
public @interface FeatureConstants {
    // FEATURE_CONSTANTS_JAVA_INTERFACE_START
    /**
     * Shows the user that tapping the avatar of the Account settings opens the Google Account
     * profile picture picker.
     */
    String ACCOUNT_SETTINGS_AVATAR_CUSTOMIZATION = "IPH_AccountSettingsAvatarCustomization";

    String ACCOUNT_SETTINGS_HISTORY_SYNC = "IPH_AccountSettingsHistorySync";

    String ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_ADD_TO_BOOKMARKS_FEATURE =
            "IPH_AdaptiveButtonInTopToolbarCustomization_AddToBookmarks";

    String ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_NEW_TAB_FEATURE =
            "IPH_AdaptiveButtonInTopToolbarCustomization_NewTab";

    String ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_OPEN_IN_BROWSER_FEATURE =
            "IPH_AdaptiveButtonInTopToolbarCustomization_OpenInBrowser";

    String ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_READ_ALOUD_FEATURE =
            "IPH_AdaptiveButtonInTopToolbarCustomization_ReadAloud";

    String ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_SHARE_FEATURE =
            "IPH_AdaptiveButtonInTopToolbarCustomization_Share";

    String ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_TRANSLATE_FEATURE =
            "IPH_AdaptiveButtonInTopToolbarCustomization_Translate";

    String ADAPTIVE_BUTTON_IN_TOP_TOOLBAR_CUSTOMIZATION_VOICE_SEARCH_FEATURE =
            "IPH_AdaptiveButtonInTopToolbarCustomization_VoiceSearch";

    String ADAPTIVE_BUTTON_PIN_GLIC_TOOLBAR_BUTTON_FEATURE =
            "IPH_AdaptiveButtonPinGlicToolbarButton";

    /** A hint to activate AI Mode on Android Desktop via keystrokes. */
    String AIM_ACTIVATION_HINT = "IPH_AimActivationHint";

    /**
     * Nudges the user to move the top address bar to the bottom in the bottom bar education flow.
     */
    String ANDROID_BOTTOM_BAR_ADDRESS_BAR = "IPH_AndroidBottomBarAddressBar";

    /** Bottom bar education bubble and tooltips. */
    String ANDROID_BOTTOM_BAR_EDUCATION = "IPH_AndroidBottomBarEducation";

    /** Bottom bar education tooltip tour shown after the user opts in. */
    String ANDROID_BOTTOM_BAR_EDUCATION_TOOLTIPS = "IPH_AndroidBottomBarEducationTooltips";

    /** Standalone tooltip pointing at the Gemini button when it appears after onboarding. */
    String ANDROID_BOTTOM_BAR_GLIC_STANDALONE = "IPH_AndroidBottomBarGlicStandalone";

    String ANDROID_TAB_DECLUTTER_FEATURE = "IPH_AndroidTabDeclutter";
    String ANDROID_TIPS_OPT_IN_PROMO_FEATURE = "IPH_AndroidTipsOptInPromo";
    String ANDROID_VERTICAL_TABS_NEW_LABEL = "IPH_AndroidVerticalTabsNewLabel";
    String ANDROID_VERTICAL_TABS_PROMO_FEATURE = "IPH_AndroidVerticalTabsPromo";

    String APP_LANGUAGE_PROMO_FEATURE = "IPH_AppLanguagePromo";
    String APP_RATING_PROMPT_FEATURE = "IPH_AppRatingPrompt";
    String APP_SPECIFIC_HISTORY_FEATURE = "IPH_AppSpecificHistory";
    String ARCHIVED_TABS_AUTO_DELETE_PROMO_FEATURE = "IPH_ArchivedTabsAutoDeletePromo";

    String AUTO_DARK_OPT_OUT_FEATURE = "IPH_AutoDarkOptOut";

    String AUTO_DARK_USER_EDUCATION_MESSAGE_FEATURE = "IPH_AutoDarkUserEducationMessage";

    String AUTO_DARK_USER_EDUCATION_MESSAGE_OPT_IN_FEATURE =
            "IPH_AutoDarkUserEducationMessageOptIn";

    /** Cooldown group for blue bubble IPHs on Android. */
    String BLUE_BUBBLE_COOLDOWN_GROUP = "IPH_BlueBubbleCooldownGroup";

    String BOOKMARK_BAR_VISIBILITY_FEATURE = "IPH_BookmarkBarVisibility";

    String BOTTOM_TOOLBAR_FEATURE = "IPH_BottomToolbarTip";

    String CCT_HISTORY_FEATURE = "IPH_CCTHistory";

    String CCT_MINIMIZED_FEATURE = "IPH_CCTMinimized";

    String CHROME_HOME_EXPAND_FEATURE = "IPH_ChromeHomeExpand";

    String CHROME_HOME_PULL_TO_REFRESH_FEATURE = "IPH_ChromeHomePullToRefresh";

    /** An IPH feature to show the first re-engagement notification. */
    String CHROME_REENGAGEMENT_NOTIFICATION_1_FEATURE = "IPH_ChromeReengagementNotification1";

    /** An IPH feature to show the second re-engagement notification. */
    String CHROME_REENGAGEMENT_NOTIFICATION_2_FEATURE = "IPH_ChromeReengagementNotification2";

    /** An IPH feature to show the third re-engagement notification. */
    String CHROME_REENGAGEMENT_NOTIFICATION_3_FEATURE = "IPH_ChromeReengagementNotification3";

    String CONTEXTUAL_PAGE_ACTIONS_ACTION_CHIP = "IPH_ContextualPageActions_ActionChip";

    String CONTEXTUAL_PAGE_ACTIONS_QUIET_VARIANT = "IPH_ContextualPageActions_QuietVariant";

    String DATA_SAVER_DETAIL_FEATURE = "IPH_DataSaverDetail";

    String DATA_SAVER_MILESTONE_PROMO_FEATURE = "IPH_DataSaverMilestonePromo";

    String DATA_SAVER_PREVIEW_FEATURE = "IPH_DataSaverPreview";

    String DEFAULT_BROWSER_PROMO_MAGIC_STACK = "IPH_DefaultBrowserPromoMagicStack";

    String DEFAULT_BROWSER_PROMO_MESSAGES = "IPH_DefaultBrowserPromoMessages";

    String DEFAULT_BROWSER_PROMO_SETTING_CARD = "IPH_DefaultBrowserPromoSettingCard";

    String DOWNLOAD_HOME_FEATURE = "IPH_DownloadHome";

    String DOWNLOAD_INDICATOR_FEATURE = "IPH_DownloadIndicator";

    /**
     * An IPH feature that points to the download progress infobar and informs users that downloads
     * are now faster than before.
     */
    String DOWNLOAD_INFOBAR_DOWNLOADS_ARE_FASTER_FEATURE = "IPH_DownloadInfoBarDownloadsAreFaster";

    /**
     * An IPH feature informing the users that even though infobar was closed, downloads are still
     * continuing in the background.
     */
    String DOWNLOAD_INFOBAR_DOWNLOAD_CONTINUING_FEATURE = "IPH_DownloadInfoBarDownloadContinuing";

    String DOWNLOAD_PAGE_FEATURE = "IPH_DownloadPage";

    String DOWNLOAD_PAGE_SCREENSHOT_FEATURE = "IPH_DownloadPageScreenshot";

    /**
     * An IPH feature indicating to users that there are settings for downloads and they are
     * accessible through Downloads Home.
     */
    String DOWNLOAD_SETTINGS_FEATURE = "IPH_DownloadSettings";

    /** An IPH feature to show on a card menu on the FeedNewTabPage. */
    String FEED_CARD_MENU_FEATURE = "IPH_FeedCardMenu";

    /** An IPH feature to show on the feed header menu button of the FeedNewTabPage. */
    String FEED_HEADER_MENU_FEATURE = "IPH_FeedHeaderMenu";

    /** An IPH feature to prompt users to pull-to-refresh feed. */
    String FEED_SWIPE_REFRESH_FEATURE = "IPH_FeedSwipeRefresh";

    String FULLSCREEN_SIGNIN_PROMO_FEATURE = "IPH_FullscreenSigninPromo";

    /** Used to track user engagement with the fusebox attachment button. */
    String FUSEBOX_ATTACHMENT_FEATURE = "IPH_FuseboxAttachment";

    /** An IPH feature to prompt users to discover the fusebox (+) button. */
    String FUSEBOX_PLUS_BUTTON_HINT_FEATURE = "IPH_FuseboxPlusButtonHint";

    /** A generic IPH feature to always trigger help UI when asked. */
    String GENERIC_ALWAYS_TRIGGER_HELP_UI_FEATURE = "IPH_GenericAlwaysTriggerHelpUiFeature";

    /** An IPH feature to prompt users to use the back swipe. */
    String GESTURE_USER_EDUCATION = "IPH_GestureUserEducation";

    /** An IPH feature to show on the Glic Promo on Android. */
    String GLIC_PROMO_ANDROID_FEATURE = "IPH_GlicPromoAndroid";

    /**
     * An IPH feature prompting user that app menu has a menu for managing multiple Chrome windows
     * with instance switcher.
     */
    String INSTANCE_SWITCHER = "IPH_InstanceSwitcher";

    /** Cooldown group for interruptive IPHs on Android. */
    String INTERRUPTIVE_IPH_COOLDOWN_GROUP = "IPH_InterruptiveIphCooldownGroup";

    /**
     * An IPH feature that shows after the extensions menu is uninstalled to inform users to manage
     * their extensions in the app menu.
     */
    String IPH_EXTENSIONS_MANAGE_APP_MENU_FEATURE = "IPH_ExtensionsManageAppMenu";

    /**
     * An IPH feature that informs users how to manage site access for a newly installed extension
     * whose permissions are withheld on click.
     */
    String IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL = "IPH_ExtensionsManageSiteAccessTutorial";

    /**
     * An IPH feature that shows after the first extension is installed to inform users to manage
     * their extensions in the toolbar.
     */
    String IPH_EXTENSIONS_MANAGE_TOOLBAR_FEATURE = "IPH_ExtensionsManageToolbar";

    /** An IPH feature that shows when an extension is pinned by default. */
    String IPH_EXTENSIONS_PINNED_BY_DEFAULT_FEATURE = "IPH_ExtensionsPinnedByDefault";

    /**
     * An IPH feature to inform users that they can close all Incognito windows by tapping the
     * Incognito indicator.
     */
    String IPH_INCOGNITO_INDICATOR_CLOSE_ALL_WINDOWS = "IPH_IncognitoIndicatorCloseAllWindows";

    /** An IPH feature attached to the mic button in the toolbar prompring user to try voice. */
    String IPH_MIC_TOOLBAR_FEATURE = "IPH_MicToolbar";

    /** An IPH feature to inform users about the pdf download option in the app menu. */
    String IPH_PDF_PAGE_DOWNLOAD = "IPH_PdfPageDownload";

    /** An IPH feature to inform users about the screenshot sharing feature. */
    String IPH_SHARE_SCREENSHOT_FEATURE = "IPH_ShareScreenshot";

    /** An IPH feature to inform users about the tab switcher feature on an XR device. */
    String IPH_TAB_SWITCHER_XR = "IPH_TabSwitcherXR";

    /** An IPH feature to inform users about the tab tearing gesture on an XR device. */
    String IPH_TAB_TEARING_XR = "IPH_TabTearingXR";

    /** An IPH feature to inform users that the touch to search panel can be expanded. */
    String IPH_TOUCH_TO_SEARCH_CALLOUT = "IPH_TouchToSearchCallout";

    String KEYBOARD_ACCESSORY_ACCOUNT_NAME_EMAIL_SUGGESTION_FEATURE =
            "IPH_AutofillAccountNameEmailSuggestion";

    String KEYBOARD_ACCESSORY_AUTOFILL_AI_SPII_DISCLAIMER_FEATURE =
            "IPH_AutofillAmbientAutofillSpiiDisclaimer";

    String KEYBOARD_ACCESSORY_AUTOFILL_AI_VALUABLES_FEATURE = "IPH_AutofillAiValuables";

    String KEYBOARD_ACCESSORY_ENABLE_LOYALTY_CARDS_FEATURE = "IPH_AutofillEnableLoyaltyCards";

    String KEYBOARD_ACCESSORY_EXTERNAL_ACCOUNT_PROFILE_FEATURE =
            "IPH_AutofillExternalAccountProfileSuggestion";

    String KEYBOARD_ACCESSORY_HOME_WORK_PROFILE_SUGGESTION_FEATURE =
            "IPH_AutofillHomeWorkProfileSuggestion";

    String KEYBOARD_ACCESSORY_PAYMENT_CARD_INFO_RETRIEVAL_FEATURE =
            "IPH_AutofillCardInfoRetrievalSuggestion";

    String KEYBOARD_ACCESSORY_PAYMENT_OFFER_FEATURE = "IPH_KeyboardAccessoryPaymentOffer";

    String KEYBOARD_ACCESSORY_PAYMENT_VIRTUAL_CARD_DISABLED_FEATURE =
            "IPH_AutofillDisabledVirtualCardSuggestion";

    String KEYBOARD_ACCESSORY_PAYMENT_VIRTUAL_CARD_FEATURE = "IPH_AutofillVirtualCardSuggestion";

    String KEYBOARD_ACCESSORY_VIRTUAL_CARD_CVC_FILL_FEATURE =
            "IPH_AutofillVirtualCardCVCSuggestion";

    /** An IPH feature to prompt users to select the 'Add to group' option in the App 3-Dot menu. */
    String MENU_ADD_TO_GROUP = "IPH_MenuAddToGroup";

    /** An IPH feature to inform users about Most Visited Tile context menu "Pin this shortcut". */
    String MOST_VISITED_TILES_CUSTOMIZATION_PIN = "IPH_MostVisitedTilesCustomizationPin";

    /** An IPH feature to inform users about the NTP theme customization options. */
    String NEW_TAB_PAGE_THEME_CUSTOMIZATION_FEATURE = "IPH_NewTabPageThemeCustomization";

    /** An IPH feature to track the NTP theme customization promo card in the Magic Stack. */
    String NEW_TAB_PAGE_THEME_CUSTOMIZATION_MAGIC_STACK_FEATURE =
            "IPH_NewTabPageThemeCustomizationMagicStack";

    String NOTIFICATION_PERMISSION_PROMO_FEATURE = "IPH_NotificationPermissionPromo";

    /** An IPH feature to animate the NTP search box (+) button and hint text. */
    String NTP_FUSEBOX_ANIMATION_FEATURE = "IPH_NtpFuseboxAnimation";

    String ON_STARTUP_SETTINGS_NEW_LABEL = "IPH_OnStartupSettingsNewLabel";

    /** An IPH feature to inform about changing permissions in PageInfo. */
    String PAGE_INFO_FEATURE = "IPH_PageInfo";

    /** An IPH feature to inform users about the StoreInfo feature in PageInfo. */
    String PAGE_INFO_STORE_INFO_FEATURE = "IPH_PageInfoStoreInfo";

    String PAGE_SUMMARY_PDF_MENU_FEATURE = "IPH_PageSummaryPdfMenu";

    String PAGE_SUMMARY_WEB_MENU_FEATURE = "IPH_PageSummaryWebMenu";

    String PAGE_ZOOM_FEATURE = "IPH_PageZoom";

    String PREVIEWS_OMNIBOX_UI_FEATURE = "IPH_PreviewsOmniboxUI";

    String READER_MODE_DISTILL_IN_APP_FEATURE = "IPH_ReaderModeDistillInApp";

    String READ_ALOUD_APP_MENU_FEATURE = "IPH_ReadAloudAppMenuFeature";

    String READ_ALOUD_EXPANDED_PLAYER_FEATURE = "IPH_ReadAloudExpandedPlayerFeature";

    String READ_ALOUD_PLAYBACK_MODE_FEATURE = "IPH_ReadAloudPlaybackModeFeature";

    String READ_LATER_APP_MENU_BOOKMARKS_FEATURE = "IPH_ReadLaterAppMenuBookmarks";

    String READ_LATER_APP_MENU_BOOKMARK_THIS_PAGE_FEATURE = "IPH_ReadLaterAppMenuBookmarkThisPage";

    String READ_LATER_BOTTOM_SHEET_FEATURE = "IPH_ReadLaterBottomSheet";

    /**
     * An IPH feature prompting user that they can find their recently closed tabs and windows in
     * the 'Recent tabs' surface.
     */
    String RECENT_TABS = "IPH_RecentTabs";

    String REQUEST_DESKTOP_SITE_DEFAULT_ON_FEATURE = "IPH_RequestDesktopSiteDefaultOn";

    String REQUEST_DESKTOP_SITE_EXCEPTIONS_GENERIC_FEATURE =
            "IPH_RequestDesktopSiteExceptionsGeneric";

    String REQUEST_DESKTOP_SITE_WINDOW_SETTING_FEATURE = "IPH_RequestDesktopSiteWindowSetting";

    /**
     * An IPH feature to inform users that tabs from another synced device can be restored on FRE.
     */
    String RESTORE_TABS_ON_FRE_FEATURE = "IPH_RestoreTabsOnFRE";

    String SEARCH_ENGINE_CHOICE_PROMO_FEATURE = "IPH_SearchEngineChoicePromo";

    /** IPH for Send Tab to Self entry point in the omnibox long-press menu */
    String SEND_TAB_TO_SELF_OMNIBOX = "IPH_SendTabToSelfOmnibox";

    /** An IPH feature to inform users about the link-to-text on selection share. */
    String SHARED_HIGHLIGHTING_BUILDER_FEATURE = "IPH_SharedHighlightingBuilder";

    /** An IPH feature encouraging users to create highlights. */
    String SHARED_HIGHLIGHTING_RECEIVER_FEATURE = "IPH_SharedHighlightingReceiver";

    /** An IPH feature to inform users about the Webnotes Stylize feature in Sharing Hub. */
    String SHARING_HUB_WEBNOTES_STYLIZE_FEATURE = "IPH_SharingHubWebnotesStylize";

    /**
     * An IPH that shows when a page is detected to be shopping related that shows the user a menu
     * item is available to track price.
     */
    String SHOPPING_LIST_MENU_ITEM_FEATURE = "IPH_ShoppingListMenuItem";

    /** An IPH feature to inform users that Site Controls have moved to the app menu. */
    String SITE_CONTROLS_FEATURE = "IPH_SiteControls";

    /** An IPH feature to show a card item on grid tab switcher to educate drag-and-drop. */
    String TAB_GROUPS_DRAG_AND_DROP_FEATURE = "IPH_TabGroupsDragAndDrop";

    /** An IPH feature to highlight a synced tab group on the GTS. */
    String TAB_GROUPS_REMOTE_GROUP = "IPH_TabGroupsRemoteGroup";

    /** An IPH feature to show a highlight on the toolbar button to show the tab group surface. */
    String TAB_GROUPS_SURFACE = "IPH_TabGroupsSurface";

    /**
     * An IPH feature to show a highlight on the toolbar button to show the tab group surface after
     * hiding a tab group.
     */
    String TAB_GROUPS_SURFACE_ON_HIDE = "IPH_TabGroupsSurfaceOnHide";

    /**
     * An IPH feature to show description text on the tab group creation dialog teaching the user
     * about tab group sync and save functionality.
     */
    String TAB_GROUP_CREATION_DIALOG_SYNC_TEXT_FEATURE = "IPH_TabGroupCreationDialogSyncText";

    /**
     * An IPH feature that explains through a bottom sheet that changes to shared tab groups are
     * visible to everyone.
     */
    String TAB_GROUP_SHARE_NOTICE_FEATURE = "IPH_TabGroupShareNotice";

    /**
     * An IPH feature that shows a notification bubble for updated tab groups. The bubble appears on
     * the group title when the group is collapsed and on updated tabs when the group is expanded.
     */
    String TAB_GROUP_SHARE_NOTIFICATION_BUBBLE_ON_STRIP_FEATURE =
            "IPH_TabGroupSharedNotificationBubbleOnStrip";

    /**
     * A simple IPH bubble and highlight on the tab switcher button the first time there's an
     * activity dot visible. Teaches the user what the dot means.
     */
    String TAB_GROUP_SHARE_UPDATE_FEATURE = "IPH_TabGroupShareUpdate";

    /**
     * A simple IPH bubble and highlight on the tab switcher button or tab group pane button when
     * the user updates their version of Chrome and regains access to shared tab groups.
     */
    String TAB_GROUP_SHARE_VERSION_UPDATE_FEATURE = "IPH_TabGroupShareVersionUpdate";

    /**
     * An IPH feature prompting users that all their tab groups can be found in the 'Tab groups' app
     * menu entry.
     */
    String TAB_GROUP_SYNC_APP_MENU_FEATURE = "IPH_TabGroupSyncAppMenu";

    /** An IPH feature to show when tab group is synced across devices. */
    String TAB_GROUP_SYNC_ON_STRIP_FEATURE = "IPH_TabGroupSyncOnStrip";

    /** An IPH feature to prompt users in the Tab Picker to select tabs for search. */
    String TAB_PICKER_SELECT_TABS_FEATURE = "IPH_TabPickerSelectTabs";

    /**
     * An IPH feature to prompt users to select the 'Add to group' option in the Tab Switcher 3-Dot
     * menu.
     */
    String TAB_SWITCHER_ADD_TO_GROUP = "IPH_TabSwitcherAddToGroup";

    /** An IPH feature to prompt users to open the tab switcher after a navigation. */
    String TAB_SWITCHER_BUTTON_FEATURE = "IPH_TabSwitcherButton";

    /**
     * An IPH feature to prompt users to open the tab switcher to switch to incognito when incognito
     * tabs are present.
     */
    String TAB_SWITCHER_BUTTON_SWITCH_INCOGNITO = "IPH_TabSwitcherButtonSwitchIncognito";

    /** An IPH feature to prompt users to use the back button on the three dot app menu. */
    String THREE_DOT_MENU_BACK_BUTTON = "IPH_ThreeDotMenuBackButton";

    String TRANSLATE_MENU_BUTTON_FEATURE = "IPH_TranslateMenuButton";

    // FEATURE_CONSTANTS_JAVA_INTERFACE_END
}
