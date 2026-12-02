// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.flags;

import org.chromium.base.BaseFeatures;
import org.chromium.base.FeatureMap;
import org.chromium.base.MutableBooleanParamWithSafeDefault;
import org.chromium.base.MutableFlagWithSafeDefault;
import org.chromium.base.MutableIntParamWithSafeDefault;
import org.chromium.base.MutableParamWithSafeDefault;
import org.chromium.base.SysUtils;
import org.chromium.base.TimeUtils;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.cached_flags.BooleanCachedFeatureParam;
import org.chromium.components.cached_flags.CachedFeatureParam;
import org.chromium.components.cached_flags.CachedFlag;
import org.chromium.components.cached_flags.DoubleCachedFeatureParam;
import org.chromium.components.cached_flags.IntCachedFeatureParam;
import org.chromium.components.cached_flags.StringCachedFeatureParam;

import java.util.List;
import java.util.Map;

/**
 * A list of feature flags exposed to Java.
 *
 * <p>This class lists flags exposed to Java as String constants. The String value of each feature
 * name must exactly match the corresponding C++ feature name string |kFeaturesExposedToJava| in
 * chrome/browser/flags/android/chrome_feature_list.cc.
 *
 * <p>This class also provides convenience methods to access values of flags and their field trial
 * parameters through {@link ChromeFeatureMap}.
 *
 * <p>Chrome-layer {@link CachedFlag}s and {@link MutableFlagWithSafeDefault}s are instantiated
 * here, as well as {@link CachedFeatureParam}s and {@link MutableParamWithSafeDefault}s.
 */
@NullMarked
public abstract class ChromeFeatureList {

    /** Prevent instantiation. */
    private ChromeFeatureList() {}

    /**
     * Convenience method to check Chrome-layer feature flags, see {@link
     * FeatureMap#isEnabledInNative(String)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static boolean isEnabled(String featureName) {
        return ChromeFeatureMap.isEnabled(featureName);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeature(String, String)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     *
     * @deprecated Use {@link ChromeFeatureList#getFieldTrialParamByFeatureAsString(String, String)}
     *     instead.
     */
    public static String getFieldTrialParamByFeature(String featureName, String paramName) {
        return ChromeFeatureMap.getInstance().getFieldTrialParamByFeature(featureName, paramName);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeatureAsBoolean(String, String, boolean)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     *
     * @deprecated Use {@link ChromeFeatureList#getFieldTrialParamByFeatureAsBoolean(String,
     *     String)} instead.
     */
    public static boolean getFieldTrialParamByFeatureAsBoolean(
            String featureName, String paramName, boolean defaultValue) {
        return ChromeFeatureMap.getInstance()
                .getFieldTrialParamByFeatureAsBoolean(featureName, paramName, defaultValue);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeatureAsBoolean(String, String)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static boolean getFieldTrialParamByFeatureAsBoolean(
            String featureName, String paramName) {
        return ChromeFeatureMap.getInstance()
                .getFieldTrialParamByFeatureAsBoolean(featureName, paramName);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeatureAsInt(String, String, int)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     *
     * @deprecated Use {@link ChromeFeatureList#getFieldTrialParamByFeatureAsInt(String, String)}
     *     instead.
     */
    public static int getFieldTrialParamByFeatureAsInt(
            String featureName, String paramName, int defaultValue) {
        return ChromeFeatureMap.getInstance()
                .getFieldTrialParamByFeatureAsInt(featureName, paramName, defaultValue);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeatureAsInt(String, String)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static int getFieldTrialParamByFeatureAsInt(String featureName, String paramName) {
        return ChromeFeatureMap.getInstance()
                .getFieldTrialParamByFeatureAsInt(featureName, paramName);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeatureAsDouble(String, String, double)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     *
     * @deprecated Use {@link ChromeFeatureList#getFieldTrialParamByFeatureAsDouble(String, String)}
     *     instead.
     */
    public static double getFieldTrialParamByFeatureAsDouble(
            String featureName, String paramName, double defaultValue) {
        return ChromeFeatureMap.getInstance()
                .getFieldTrialParamByFeatureAsDouble(featureName, paramName, defaultValue);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeatureAsDouble(String, String)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static double getFieldTrialParamByFeatureAsDouble(String featureName, String paramName) {
        return ChromeFeatureMap.getInstance()
                .getFieldTrialParamByFeatureAsDouble(featureName, paramName);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeatureAsString(String, String, String)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     *
     * @deprecated This should only be used in tests. In production, use {@link
     *     ChromeFeatureList#getFieldTrialParamByFeatureAsString(String, String)} instead.
     */
    public static String getFieldTrialParamByFeatureAsString(
            String featureName, String paramName, String defaultValue) {
        return ChromeFeatureMap.getInstance()
                .getFieldTrialParamByFeatureAsString(featureName, paramName, defaultValue);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamByFeatureAsString(String, String)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static String getFieldTrialParamByFeatureAsString(String featureName, String paramName) {
        return ChromeFeatureMap.getInstance()
                .getFieldTrialParamByFeatureAsString(featureName, paramName);
    }

    /**
     * Convenience method to get Chrome-layer feature field trial params, see {@link
     * FeatureMap#getFieldTrialParamsForFeature(String)}.
     *
     * <p>Note: Features queried through this API must be added to the array
     * |kFeaturesExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static Map<String, String> getFieldTrialParamsForFeature(String featureName) {
        return ChromeFeatureMap.getInstance().getFieldTrialParamsForFeature(featureName);
    }

    /**
     * Convenience method to get the value of a Chrome-layer feature param, see {@link
     * FeatureMap#getParamValueAsBoolean(String, String)}.
     *
     * <p>Note: Params queried through this API must be added to the array
     * |kBooleanParamsExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static boolean getParamValueAsBoolean(String featureName, String paramName) {
        return ChromeFeatureMap.getInstance().getParamValueAsBoolean(featureName, paramName);
    }

    /**
     * Convenience method to get the value of a Chrome-layer feature param, see {@link
     * FeatureMap#getParamValueAsInt(String, String)}.
     *
     * <p>Note: Params queried through this API must be added to the array |kIntParamsExposedToJava|
     * in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static int getParamValueAsInt(String featureName, String paramName) {
        return ChromeFeatureMap.getInstance().getParamValueAsInt(featureName, paramName);
    }

    /**
     * Convenience method to get the value of a Chrome-layer feature param, see {@link
     * FeatureMap#getParamValueAsDouble(String, String)}.
     *
     * <p>Note: Params queried through this API must be added to the array
     * |kDoubleParamsExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static double getParamValueAsDouble(String featureName, String paramName) {
        return ChromeFeatureMap.getInstance().getParamValueAsDouble(featureName, paramName);
    }

    /**
     * Convenience method to get the value of a Chrome-layer feature param, see {@link
     * FeatureMap#getParamValueAsString(String, String)}.
     *
     * <p>Note: Params queried through this API must be added to the array
     * |kStringParamsExposedToJava| in chrome/browser/flags/android/chrome_feature_list.cc
     */
    public static String getParamValueAsString(String featureName, String paramName) {
        return ChromeFeatureMap.getInstance().getParamValueAsString(featureName, paramName);
    }

    public static BooleanCachedFeatureParam newBooleanCachedFeatureParam(
            String featureName, String variationName, boolean defaultValue) {
        return new BooleanCachedFeatureParam(
                ChromeFeatureMap.getInstance(), featureName, variationName, defaultValue);
    }

    public static DoubleCachedFeatureParam newDoubleCachedFeatureParam(
            String featureName, String variationName, double defaultValue) {
        return new DoubleCachedFeatureParam(
                ChromeFeatureMap.getInstance(), featureName, variationName, defaultValue);
    }

    public static IntCachedFeatureParam newIntCachedFeatureParam(
            String featureName, String variationName, int defaultValue) {
        return new IntCachedFeatureParam(
                ChromeFeatureMap.getInstance(), featureName, variationName, defaultValue);
    }

    public static StringCachedFeatureParam newStringCachedFeatureParam(
            String featureName, String variationName, String defaultValue) {
        return new StringCachedFeatureParam(
                ChromeFeatureMap.getInstance(), featureName, variationName, defaultValue);
    }

    private static CachedFlag newCachedFlag(String featureName, boolean defaultValue) {
        return newCachedFlag(featureName, defaultValue, defaultValue);
    }

    private static CachedFlag newCachedFlag(
            String featureName, boolean defaultValue, boolean defaultValueInTests) {
        return new CachedFlag(
                ChromeFeatureMap.getInstance(), featureName, defaultValue, defaultValueInTests);
    }

    private static MutableFlagWithSafeDefault newMutableFlagWithSafeDefault(
            String featureName, boolean defaultValue) {
        return ChromeFeatureMap.getInstance().mutableFlagWithSafeDefault(featureName, defaultValue);
    }

    // Feature names.
    // LINT.IfChange(FeaturesExposedToJava)
    // keep-sorted start group_prefixes=["public static final String"]

    public static final String AAPM_BLOCKS_WEB_GPU = "AAPMBlocksWebGPU";
    public static final String ACCOUNT_FOR_SUPPRESSED_KEYBOARD_INSETS =
            "AccountForSuppressedKeyboardInsets";
    public static final String ACCOUNT_PICKER_DIALOG = "AccountPickerDialog";
    public static final String ACTOR_LIVE_NOTIFICATION = "ActorLiveNotification";
    public static final String ACTOR_LOGIN_PERMISSIONS_UI = "ActorLoginPermissionsUi";
    public static final String ACTOR_NOTIFICATION_INTENT_ROUTING = "ActorNotificationIntentRouting";
    public static final String ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING =
            "ActorSilenceNotificationsAfterFirstWorking";
    public static final String ACTOR_STEP_PROGRESS_NOTIFICATION = "ActorStepProgressNotification";
    public static final String AI_OVERLAY_DIALOG = "AiOverlayDialog";
    public static final String ALLOC_INSTANCE_ID_INCREASED_DEFAULT_RANGE =
            "AllocInstanceIdIncreasedDefaultRange";
    // Don't clean up this flag yet, BCIV is launched, so this needs to be enabled by
    // default, but some render tests need to disable this so that the hairline isn't
    // included in the screenshot. See https://crbug.com/394842006 for more details.
    public static final String ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS =
            "AllowMultipleMediaNotifications";
    public static final String ALWAYS_DRAW_COMPOSITED_TOOLBAR_HAIRLINE =
            "AlwaysDrawCompositedToolbarHairline";
    public static final String ANDROID_ACTOR_TASK_TIMEOUT = "AndroidActorTaskTimeout";
    public static final String ANDROID_ADAPTIVE_UI_TRANSITIONS = "AndroidAdaptiveUiTransitions";
    public static final String ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER =
            "AndroidAnimatedProgressBarInBrowser";
    public static final String ANDROID_APP_INTEGRATION_MODULE = "AndroidAppIntegrationModule";
    public static final String ANDROID_APP_INTEGRATION_MULTI_DATA_SOURCE =
            "AndroidAppIntegrationMultiDataSource";
    public static final String ANDROID_APP_RATING_PROMPT = "AndroidAppRatingPrompt";
    public static final String ANDROID_AUTOFILL_PREF_OBSERVER = "AndroidAutofillPrefObserver";
    public static final String ANDROID_AUTO_MINTED_TWA = "AndroidAutoMintedTWA";
    public static final String ANDROID_AUTO_PROJECTED = "AndroidAutoProjected";
    public static final String ANDROID_BEFORE_UNLOAD_SUPPORT = "AndroidBeforeUnloadSupport";
    public static final String ANDROID_BOOKMARK_BAR_DRAG_DROP = "AndroidBookmarkBarDragDrop";
    public static final String ANDROID_BOOKMARK_BAR_UI_CONTROLLER =
            "AndroidBookmarkBarUiController";
    public static final String ANDROID_BOTTOM_BAR = "AndroidBottomBar";
    public static final String ANDROID_BRICKS_NATIVE_PAGE = "AndroidBricksNativePage";
    public static final String ANDROID_CLOSE_ALL_TABS_RETAINS_PINNED_TABS =
            "AndroidCloseAllTabsRetainsPinnedTabs";
    public static final String ANDROID_CONTEXT_MENU_DISABLED_MENU_ITEMS =
            "AndroidContextMenuDisabledMenuItems";
    public static final String ANDROID_DESKTOP_BOOKMARK_DIALOG = "AndroidDesktopBookmarkDialog";
    public static final String ANDROID_DESKTOP_BOOKMARK_LAYOUT = "AndroidDesktopBookmarkLayout";
    public static final String ANDROID_DESKTOP_BOOKMARK_POPUP = "AndroidDesktopBookmarkPopup";
    public static final String ANDROID_DESKTOP_HISTORY_LAYOUT = "AndroidDesktopHistoryLayout";
    public static final String ANDROID_DESKTOP_WEB_UI_DOWNLOADS = "AndroidDesktopWebUiDownloads";
    public static final String ANDROID_DESKTOP_WEB_UI_HISTORY = "AndroidDesktopWebUiHistory";
    public static final String ANDROID_DEVICE_SIGNALS_DISCLAIMER = "AndroidDeviceSignalsDisclaimer";
    public static final String ANDROID_ELEGANT_TEXT_HEIGHT = "AndroidElegantTextHeight";
    public static final String ANDROID_FIRST_RUN_LAUNCH_BOUNDS = "AndroidFirstRunLaunchBounds";
    public static final String ANDROID_FRE_LAYOUT_UPDATE = "AndroidFreLayoutUpdate";
    public static final String ANDROID_HANDLE_PDF_IN_IFRAME = "AndroidHandlePdfInIframe";
    public static final String ANDROID_HISTORY_CLUSTERING = "AndroidHistoryClustering";
    public static final String ANDROID_KEYBOARD_SHORTCUT_HINTS = "AndroidKeyboardShortcutHints";
    public static final String ANDROID_KEYBOARD_SHORTCUT_OPEN_FILE =
            "AndroidKeyboardShortcutOpenFile";
    public static final String ANDROID_MULTIPROFILE = "AndroidMultiprofile";
    public static final String ANDROID_NEW_MANAGEMENT_NOTICE = "AndroidNewManagementNotice";
    public static final String ANDROID_NEW_TAB_BUTTON_TABSTRIP_WEB_UI =
            "AndroidNewTabButtonTabstripWebUI";
    public static final String ANDROID_OMNIBOX_FOCUSED_NEW_TAB_PAGE =
            "AndroidOmniboxFocusedNewTabPage";
    public static final String ANDROID_OPEN_INCOGNITO_AS_WINDOW = "AndroidOpenIncognitoAsWindow";
    public static final String ANDROID_OPEN_INCOGNITO_AS_WINDOW_RESTRICTIONS =
            "AndroidOpenIncognitoAsWindowRestrictions";
    public static final String ANDROID_PAGE_INFO_AS_APP_MENU_ITEM = "AndroidPageInfoAsAppMenuItem";
    public static final String ANDROID_PROGRESS_BAR_CANCEL_ON_WINDOW_INVISIBLE =
            "AndroidProgressBarCancelOnWindowInvisible";
    public static final String ANDROID_PROGRESS_BAR_VISUAL_UPDATE =
            "AndroidProgressBarVisualUpdate";
    public static final String ANDROID_SAVE_CARD_NON_BLOCKING_DIALOG =
            "AndroidSaveCardNonBlockingDialog";
    public static final String ANDROID_SETTINGS_URL = "AndroidSettingsUrl";
    public static final String ANDROID_SET_GOOGLE_ACCOUNT_IN_HELP = "AndroidSetGoogleAccountInHelp";
    public static final String ANDROID_STARTUP_IMPROVEMENTS = "AndroidStartupImprovements";
    // TODO(crbug.com/427496366): Remove once internal clank reference in
    // ChromeDataSharingUIDelegatePTTest is removed.
    public static final String ANDROID_SURFACE_COLOR_UPDATE = "AndroidSurfaceColorUpdate";
    public static final String ANDROID_TABSTRIP_STARTUP_CAPTURE_BUG_FIX =
            "AndroidTabstripStartupCaptureBugFix";
    public static final String ANDROID_TAB_DECLUTTER_ARCHIVE_ON_DESKTOP =
            "AndroidTabDeclutterArchiveOnDesktop";
    public static final String ANDROID_TAB_DECLUTTER_DEDUPE_TAB_IDS_KILL_SWITCH =
            "AndroidTabDeclutterDedupeTabIdsKillSwitch";
    public static final String ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS =
            "AndroidTabPersistentStoreActiveTabPrefs";
    public static final String ANDROID_TAB_SKIP_SAVE_TABS_TASK_KILLSWITCH =
            "AndroidTabSkipSaveTabsTaskKillswitch";
    public static final String ANDROID_TAB_UI_REFACTOR = "AndroidTabUiRefactor";
    public static final String ANDROID_THEME_RESOURCE_PROVIDER = "AndroidThemeResourceProvider";
    public static final String ANDROID_TIPS_NOTIFICATIONS = "AndroidTipsNotifications";
    public static final String ANDROID_TIPS_NOTIFICATIONS_V2 = "AndroidTipsNotificationsV2";
    public static final String ANDROID_TOOLBAR_CAPTURE_ON_DESKTOP =
            "AndroidToolbarCaptureOnDesktop";
    public static final String ANDROID_VERTICAL_TABS = "AndroidVerticalTabs";
    public static final String ANDROID_WINDOW_MANAGEMENT_WEB_API = "AndroidWindowManagementWebApi";
    public static final String ANDROID_XR_IMMERSIVE_PLAYER = "AndroidXrImmersivePlayer";
    public static final String ANDROID_XR_USES_SURFACE_CONTROL = "AndroidXRUsesSurfaceControl";
    public static final String ANDROID_ZOOM_IMMERSIVE = "AndroidZoomImmersive";
    public static final String ANIMATED_IMAGE_DRAG_SHADOW = "AnimatedImageDragShadow";
    public static final String ANNOTATED_PAGE_CONTENTS_VIRTUAL_STRUCTURE =
            "AnnotatedPageContentsVirtualStructure";
    public static final String APB144_PATCH1 = "Apb144Patch1";
    public static final String APB144_PATCH2 = "Apb144Patch2";
    public static final String APB144_PATCH3 = "Apb144Patch3";
    public static final String APB144_PATCH4 = "Apb144Patch4";
    public static final String APB144_PATCH6 = "Apb144Patch6";
    public static final String APB144_PATCH7 = "Apb144Patch7";
    public static final String APB144_PATCH8 = "Apb144Patch8";
    public static final String APP_SPECIFIC_HISTORY = "AppSpecificHistory";
    public static final String APP_SPECIFIC_HISTORY_VIEW_INTENT = "AppSpecificHistoryViewIntent";
    public static final String ARCHIVED_TABS_TEARDOWN = "ArchivedTabsTeardown";
    public static final String ASYNC_FIRST_FRAME_DRAWN = "AsyncFirstFrameDrawn";
    public static final String ASYNC_NOTIFICATION_MANAGER = "AsyncNotificationManager";
    public static final String ASYNC_NOTIFICATION_MANAGER_FOR_DOWNLOAD =
            "AsyncNotificationManagerForDownload";
    public static final String AUTOFILL_AI_AVAILABLE_BY_DEFAULT = "AutofillAiAvailableByDefault";
    public static final String AUTOFILL_AI_LIMIT_SUGGESTION_WIDTH =
            "AutofillAiLimitSuggestionWidth";
    public static final String AUTOFILL_AI_ONLINE_MODEL_TOGGLE_NEW_TITLE =
            "AutofillAiOnlineModelToggleNewTitle";
    public static final String AUTOFILL_AI_REAUTH_REQUIRED = "AutofillAiReauthRequired";
    public static final String AUTOFILL_AI_SHOW_DIALOG_IN_SETTINGS_WHEN_UPSTREAMING_FAILS =
            "AutofillAiShowDialogInSettingsWhenUpstreamingFails";
    public static final String AUTOFILL_AI_SHOW_WALLET_DISABLED_BANNER =
            "AutofillAiShowWalletDisabledBanner";
    public static final String AUTOFILL_AI_USE_MATERIAL_DATE_PICKER_IN_ENTITY_EDITOR =
            "AutofillAiUseMaterialDatePickerInEntityEditor";
    public static final String AUTOFILL_AI_USE_PRIVATE_AI = "AutofillAiUsePrivateAi";
    public static final String AUTOFILL_AI_WALLET_PASS_BRANDING_2026 =
            "AutofillAiWalletPassBranding2026";
    public static final String AUTOFILL_AI_WALLET_SHOPPING = "AutofillAiWalletShopping";
    public static final String AUTOFILL_AI_WITH_DATA_SCHEMA = "AutofillAiWithDataSchema";
    public static final String AUTOFILL_AMBIENT_AUTOFILL = "AutofillAmbientAutofill";
    public static final String AUTOFILL_AMBIENT_AUTOFILL_SUPPRESSION =
            "AutofillAmbientAutofillSuppression";
    public static final String AUTOFILL_ANDROID_DESKTOP_KEYBOARD_ACCESSORY_REVAMP =
            "AutofillAndroidDesktopKeyboardAccessoryRevamp";
    public static final String AUTOFILL_ANDROID_DESKTOP_SUPPRESS_ACCESSORY_ON_EMPTY =
            "AutofillAndroidDesktopSuppressAccessoryOnEmpty";
    public static final String AUTOFILL_ANDROID_KEYBOARD_ACCESSORY_DYNAMIC_POSITIONING =
            "AutofillAndroidKeyboardAccessoryDynamicPositioning";
    public static final String AUTOFILL_ANDROID_KEYBOARD_ACCESSORY_HOVER_PREVIEW =
            "AutofillAndroidKeyboardAccessoryHoverPreview";
    public static final String AUTOFILL_CARD_SCANNING_BUGFIXES = "AutofillCardScanningBugfixes";
    public static final String AUTOFILL_ENABLE_AI_BASED_AMOUNT_EXTRACTION =
            "AutofillEnableAiBasedAmountExtraction";
    public static final String AUTOFILL_ENABLE_BUY_NOW_PAY_LATER = "AutofillEnableBuyNowPayLater";
    public static final String AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS =
            "AutofillEnableGradientGoogleLogos";
    public static final String AUTOFILL_ENABLE_NEW_CARD_BENEFITS_TOGGLE_TEXT =
            "AutofillEnableNewCardBenefitsToggleText";
    public static final String AUTOFILL_ENABLE_PAY_NOW_PAY_LATER_TABS =
            "AutofillEnablePayNowPayLaterTabs";
    public static final String AUTOFILL_ENABLE_SCAN_CARD_OPTION_WHEN_NO_CARDS_SAVED =
            "AutofillEnableScanCardOptionWhenNoCardsSaved";
    public static final String AUTOFILL_ENABLE_SECURITY_TOUCH_EVENT_FILTERING_ANDROID =
            "AutofillEnableSecurityTouchEventFilteringAndroid";
    public static final String AUTOFILL_ENABLE_WALLET_BRANDING = "AutofillEnableWalletBranding";
    public static final String AUTOFILL_ENABLE_WALLET_BRANDING_V2 =
            "AutofillEnableWalletBrandingV2";
    public static final String AUTOFILL_ENABLE_WALLET_DISCLOSURE_NOTICE_PUBLIC_PASS =
            "AutofillEnableWalletDisclosureNoticePublicPass";
    public static final String AUTOFILL_ENABLE_WALLET_REMINDER_NOTICE =
            "AutofillEnableWalletReminderNotice";
    public static final String AUTOFILL_ENABLE_WALLET_REMINDER_NOTICE_PUBLIC_PASS =
            "AutofillEnableWalletReminderNoticePublicPass";
    public static final String AUTOFILL_SYNC_EWALLET_ACCOUNTS = "AutofillSyncEwalletAccounts";
    public static final String AUTOMOTIVE_BACK_BUTTON_BAR_STREAMLINE =
            "AutomotiveBackButtonBarStreamline";
    public static final String AUTO_PICTURE_IN_PICTURE_ANDROID = "AutoPictureInPictureAndroid";
    public static final String AUTO_REVOKE_SUSPICIOUS_NOTIFICATION =
            "AutoRevokeSuspiciousNotification";
    public static final String AUXILIARY_SEARCH_HISTORY_DONATION = "AuxiliarySearchHistoryDonation";
    public static final String AVOID_RECREATE_ON_TOUCHSCREEN_OR_COLOR_MODE_CHANGE =
            "AvoidRecreateOnTouchscreenOrColorModeChange";
    public static final String AVOID_TASK_TRAMPOLINES = "AvoidTaskTrampolines";
    public static final String BACKGROUND_THREAD_POOL_FIELD_TRIAL =
            "BackgroundThreadPoolFieldTrial";
    public static final String BACK_FORWARD_CACHE = "BackForwardCache";
    public static final String BACK_GESTURE_REFLECTS_DESKTOP_BEHAVIOR =
            "BackGestureReflectsDesktopBehavior";
    public static final String BLOCK_INTENTS_WHILE_LOCKED = "BlockIntentsWhileLocked";
    public static final String BOOKMARKS_BAR_CONTEXT_MENU = "BookmarksBarContextMenu";
    public static final String BOOKMARKS_BAR_NTP = "BookmarksBarNTP";
    public static final String BOOKMARK_PANE_ANDROID = "BookmarkPaneAndroid";
    public static final String BOOKMARK_WIDGET_V2 = "BookmarkWidgetV2";
    public static final String BOTTOM_CONTROLS_JANK_IMPROVEMENT = "BottomControlsJankImprovement";
    public static final String BOTTOM_SHEET_AS_BROWSER_CONTROLS = "BottomSheetAsBrowserControls";
    public static final String BOTTOM_SHEET_ON_DESKTOP_WINDOWING = "BottomSheetOnDesktopWindowing";
    public static final String BROWSER_CONTROLS_DEBUGGING = "BrowserControlsDebugging";
    public static final String BROWSER_CONTROLS_EARLY_RESIZE = "BrowserControlsEarlyResize";
    public static final String BROWSER_CONTROLS_EXTRA_HIDE_GESTURES =
            "BrowserControlsExtraHideGestures";
    public static final String BROWSER_CONTROLS_HIDING_TOKEN = "BrowserControlsHidingToken";
    public static final String BROWSER_CONTROLS_LOCKOUT_DURATION = "BrowserControlsLockoutDuration";
    public static final String BROWSER_CONTROLS_PERSISTS_ON_CVH = "BrowserControlsPersistsOnCvh";
    public static final String BROWSER_CONTROLS_SCROLL_SNAP_ANIMATION =
            "BrowserControlsScrollSnapAnimation";
    public static final String BROWSER_CONTROLS_SNAP_ON_HEIGHT_CHANGE =
            "BrowserControlsSnapOnHeightChange";
    public static final String BROWSING_DATA_MODEL = "BrowsingDataModel";
    public static final String BROWSING_HISTORY_FILTER_BY_ACTOR = "BrowsingHistoryFilterByActor";
    public static final String BROWSING_HISTORY_FILTER_BY_DEVICE = "BrowsingHistoryFilterByDevice";
    public static final String BROWSING_HISTORY_FILTER_BY_DOMAIN_V2 =
            "BrowsingHistoryFilterByDomainV2";
    public static final String BROWSING_HISTORY_FILTER_BY_TIME = "BrowsingHistoryFilterByTime";
    public static final String CACHE_IS_GOOGLE_SIGNED = "CacheIsGoogleSigned";
    public static final String CACHE_IS_MULTI_INSTANCE_API_31_ENABLED =
            "CacheIsMultiInstanceApi31Enabled";
    public static final String CCT_ALWAYS_OPEN_IN_BROWSER = "CCTAlwaysOpenInBrowser";
    public static final String CCT_AUTO_TRANSLATE = "CCTAutoTranslate";
    public static final String CCT_BLOCK_TOUCHES_DURING_ENTER_ANIMATION =
            "CCTBlockTouchesDuringEnterAnimation";
    public static final String CCT_CLIENT_DATA_HEADER = "CCTClientDataHeader";
    public static final String CCT_CLOSE_LOGGING = "CCTCloseLogging";
    public static final String CCT_DESTROY_TAB_WHEN_MODEL_IS_EMPTY =
            "CCTDestroyTabWhenModelIsEmpty";
    public static final String CCT_DONT_OVERRIDE_INTENT_MIME_TYPE = "CCTDontOverrideIntentMimeType";
    public static final String CCT_EARLY_INIT_POWER_MANAGER = "CCTEarlyInitPowerManager";
    public static final String CCT_EXTEND_TRUSTED_CDN_PUBLISHER = "CCTExtendTrustedCdnPublisher";
    public static final String CCT_FRE_IN_SAME_TASK = "CCTFreInSameTask";
    public static final String CCT_GOOGLE_BOTTOM_BAR = "CCTGoogleBottomBar";
    public static final String CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS =
            "CCTGoogleBottomBarVariantLayouts";
    public static final String CCT_INCOGNITO_AVAILABLE_TO_THIRD_PARTY =
            "CCTIncognitoAvailableToThirdParty";
    public static final String CCT_MINIMIZED_ENABLED_BY_DEFAULT = "CCTMinimizedEnabledByDefault";
    public static final String CCT_NAVIGATIONAL_PREFETCH = "CCTNavigationalPrefetch";
    public static final String CCT_NAVIGATION_INFO_SCREENSHOT = "CCTNavigationInfoScreenshot";
    public static final String CCT_NAVIGATION_METRICS = "CCTNavigationMetrics";
    public static final String CCT_OPEN_IN_BROWSER_BUTTON_IF_ALLOWED_BY_EMBEDDER =
            "CCTOpenInBrowserButtonIfAllowedByEmbedder";
    public static final String CCT_OPEN_IN_BROWSER_BUTTON_IF_ENABLED_BY_EMBEDDER =
            "CCTOpenInBrowserButtonIfEnabledByEmbedder";
    public static final String CCT_PAGE_CONTENT_REQUEST_ALLOWED = "CCTPageContentRequestAllowed";
    public static final String CCT_PAGE_CONTENT_REQUEST_ENABLED = "CCTPageContentRequestEnabled";
    public static final String CCT_REALTIME_ENGAGEMENT_EVENTS_IN_BACKGROUND =
            "CCTRealtimeEngagementEventsInBackground";
    public static final String CCT_REPORT_PARALLEL_REQUEST_STATUS =
            "CCTReportParallelRequestStatus";
    public static final String CCT_REPORT_PRERENDER_EVENTS = "CCTReportPrerenderEvents";
    public static final String CCT_RESET_TIMEOUT_ALLOWED = "CCTResetTimeoutAllowed";
    public static final String CCT_RESET_TIMEOUT_SKIP_CONFIGURATION_CHANGES =
            "CCTResetTimeoutSkipConfigurationChanges";
    public static final String CCT_RESIZABLE_FOR_THIRD_PARTIES = "CCTResizableForThirdParties";
    public static final String CCT_TAB_MODAL_DIALOG = "CCTTabModalDialog";
    public static final String CCT_TAB_RESUMPTION = "CctTabResumption";
    public static final String CCT_VERIFY_SESSION_CALLER_UID = "CCTVerifySessionCallerUid";
    public static final String CHANGE_UNFOCUSED_PRIORITY = "ChangeUnfocusedPriority";
    public static final String CHOICE_ENGINE_STATUS_REPORTING = "ChoiceEngineStatusReporting";
    public static final String CHROME_NATIVE_URL_OVERRIDING = "ChromeNativeUrlOverriding";
    public static final String CHROME_SEARCH_ONLY_CLAY_SCOPE = "ChromeSearchOnlyClayScope";
    public static final String CHROME_SURVEY_NEXT_ANDROID = "ChromeSurveyNextAndroid";
    public static final String CLAMP_AUTOMOTIVE_SCALING = "ClampAutomotiveScaling";
    public static final String CLANK_DEFAULT_SEARCH_API = "ClankDefaultSearchApi";
    public static final String CLANK_GLIC_CONTEXT_MENU = "ClankGlicContextMenu";
    public static final String CLANK_OMNIBOX_MINIMIZATION = "ClankOmniboxMinimization";
    public static final String CLANK_STARTUP_LATENCY_INJECTION = "ClankStartupLatencyInjection";
    public static final String CLANK_STARTUP_TAB_OPTIMIZATIONS = "ClankStartupTabOptimizations";
    public static final String CLANK_WHATS_NEW = "ClankWhatsNew";
    public static final String CLEAR_INTENT_WHEN_RECREATED = "ClearIntentWhenRecreated";
    public static final String COMMAND_LINE_ON_NON_ROOTED = "CommandLineOnNonRooted";
    public static final String COMMERCE_MERCHANT_VIEWER = "CommerceMerchantViewer";
    public static final String COMPOSITOR_VIEW_REMEASURE_FIX = "CompositorViewRemeasureFix";
    public static final String COMPOSITOR_VIEW_SHRINK_WHEN_KEYBOARD_HIDDEN =
            "CompositorViewShrinkWhenKeyboardHidden";
    public static final String CONTENT_CAPTURE_SEND_METADATA_FOR_DATA_SHARE =
            "ContentCaptureSendMetadataForDataShare";
    public static final String CONTEXTUAL_PAGE_ACTIONS = "ContextualPageActions";
    public static final String CONTEXTUAL_PAGE_ACTION_TAB_GROUPING =
            "ContextualPageActionTabGrouping";
    public static final String CONTEXTUAL_PANEL_CLOSE_BUTTON = "ContextualPanelCloseButton";
    public static final String CONTEXTUAL_SEARCH_DISABLE_ONLINE_DETECTION =
            "ContextualSearchDisableOnlineDetection";
    public static final String CONTEXTUAL_SEARCH_SUPPRESS_SHORT_VIEW =
            "ContextualSearchSuppressShortView";
    public static final String CONTEXTUAL_TASKS = "ContextualTasks";
    public static final String CONTEXTUAL_TASKS_ENTRY_POINTS = "ContextualTasksEntryPoints";
    public static final String CONTEXTUAL_TASKS_SIDE_PANEL = "ContextualTasksSidePanel";
    public static final String CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID = "ContextMenuCopyVideoFrame";
    public static final String CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID =
            "ContextMenuSaveVideoFrameAs";
    public static final String CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID =
            "ContextMenuPictureInPictureAndroid";
    public static final String CONTROLS_IN_BROWSER = "ControlsInBrowser";
    public static final String CONTROLS_IN_BROWSER_TOOLBAR_SWIPE_MOCK =
            "ControlsInBrowserToolbarSwipeMock";
    public static final String COPY_LINK_TO_HIGHLIGHT = "CopyLinkToHighlight";
    public static final String CRITICAL_ACTION_HISTORY = "CriticalActionHistory";
    public static final String CROSS_DEVICE_PREF_TRACKER_EXTRA_LOGS =
            "CrossDevicePrefTrackerExtraLogs";
    public static final String CROSS_DEVICE_TAB_PANE_ANDROID = "CrossDeviceTabPaneAndroid";
    public static final String CROSS_DEVICE_TASK_HANDOFF = "CrossDeviceTaskHandoff";
    public static final String CROSS_DEVICE_TASK_HANDOFF_PROPAGATE_FORM_FIELDS =
            "CrossDeviceTaskHandoffPropagateFormFields";
    public static final String CROSS_DEVICE_THEME_TRACKER = "CrossDeviceThemeTracker";
    public static final String CROSS_WINDOW_TAB_GROUP_OPERATIONS = "CrossWindowTabGroupOperations";
    public static final String DARKEN_WEBSITES_CHECKBOX_IN_THEMES_SETTING =
            "DarkenWebsitesCheckboxInThemesSetting";
    public static final String DATA_CONTROLS_SEARCH_WITH = "DataControlsSearchWith";
    public static final String DATA_SHARING = "DataSharing";
    public static final String DATA_SHARING_ENABLE_UPDATE_CHROME_UI =
            "DataSharingEnableUpdateChromeUI";
    public static final String DATA_SHARING_JOIN_ONLY = "DataSharingJoinOnly";
    public static final String DBD_PASSWORD_REMOVAL_ON_ANDROID = "DbdPasswordRemovalOnAndroid";
    public static final String DEBUG_TOOLBAR_POSITIONING = "DebugToolbarPositioning";
    public static final String DEDUPE_MEDIA_ROUTER_SESSION_REGISTRATION =
            "DedupeMediaRouterSessionRegistration";
    public static final String DEFAULT_BROWSER_PROMO_ENTRY_POINT = "DefaultBrowserPromoEntryPoint";
    public static final String DEFAULT_BROWSER_PROMO_FRE = "DefaultBrowserPromoFre";
    public static final String DEFER_ARCHIVED_TAB_MODEL_CREATION = "DeferArchivedTabModelCreation";
    public static final String DEFER_DETACHED_NATIVE_PAGE_FREEZE = "DeferDetachedNativePageFreeze";
    public static final String DEFER_NAVIGATION_STATE_CHANGED = "DeferNavigationStateChanged";
    public static final String DENSITY_CHANGE_RECREATION_RACE_FIX =
            "DensityChangeRecreationRaceFix";
    public static final String DESKTOP_ANDROID_LINK_CAPTURING = "DesktopAndroidLinkCapturing";
    public static final String DESKTOP_ANDROID_TWA_DELETE_BROWSER_DATA =
            "DesktopAndroidTWADeleteBrowserData";
    public static final String DESKTOP_ANDROID_TWA_DISCLOSURES = "DesktopAndroidTWADisclosures";
    public static final String DESKTOP_ANDROID_TWA_DISCLOSURES_HELP_LINK =
            "DesktopAndroidTWADisclosuresHelpLink";
    public static final String DESKTOP_ANDROID_WEB_APP_HEADER_APP_NAME =
            "DesktopAndroidWebAppHeaderAppName";
    public static final String DESTROY_ORPHANED_REPARENTING_TABS = "DestroyOrphanedReparentingTabs";
    public static final String DETAILED_LANGUAGE_SETTINGS = "DetailedLanguageSettings";
    public static final String DEVICE_REAUTH_REFACTOR = "DeviceReauthRefactor";
    public static final String DISABLE_GRID_TAB_SWITCHER = "DisableGridTabSwitcher";
    public static final String DISABLE_PARTNER_HOMEPAGE_ANDROID = "DisablePartnerHomepageAndroid";
    public static final String DISABLE_SCROLLBAR_OF_FADING_EDGE_SCROLLVIEW =
            "DisableScrollbarOfFadingEdgeScrollView";
    public static final String DISCO_FEED_ENDPOINT = "DiscoFeedEndpoint";
    public static final String DISPLAY_EDGE_TO_EDGE_FULLSCREEN = "DisplayEdgeToEdgeFullscreen";
    public static final String DOCUMENT_PICTURE_IN_PICTURE_API = "DocumentPictureInPictureAPI";
    public static final String DOWNLOAD_TOOLBAR_BUTTON_FOR_DESKTOP =
            "DownloadToolbarButtonForDesktop";
    public static final String DRAW_CUTOUT_EDGE_TO_EDGE = "DrawCutoutEdgeToEdge";
    public static final String EDGE_TO_EDGE_AUTOMOTIVE = "EdgeToEdgeAutomotive";
    public static final String EDGE_TO_EDGE_BOTTOM_CHIN = "EdgeToEdgeBottomChin";
    public static final String EDGE_TO_EDGE_EVERYWHERE = "EdgeToEdgeEverywhere";
    public static final String EDGE_TO_EDGE_EXTRA_LOGS = "EdgeToEdgeExtraLogs";
    public static final String EDGE_TO_EDGE_MONITOR_CONFIGURATIONS =
            "EdgeToEdgeMonitorConfigurations";
    public static final String EDGE_TO_EDGE_TABLET = "EdgeToEdgeTablet";
    public static final String EDGE_TO_EDGE_TOP_INSET = "EdgeToEdgeTopInset";
    public static final String EDGE_TO_EDGE_TOP_PAGE_COLOR_SAMPLING =
            "EdgeToEdgeTopPageColorSampling";
    public static final String EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS =
            "EdgeToEdgeUseBackupNavbarInsets";
    public static final String EMAIL_VERIFICATION_PROTOCOL = "EmailVerificationProtocol";
    public static final String ENABLE_ANDROID_SIDE_PANEL = "EnableAndroidSidePanel";
    public static final String ENABLE_ANDROID_SIDE_PANEL_DEV_FEATURE =
            "EnableAndroidSidePanelDevFeature";
    public static final String ENABLE_ANDROID_SIDE_PANEL_LOGS = "EnableAndroidSidePanelLogs";
    public static final String ENABLE_ANDROID_SIDE_PANEL_MANUAL_RESIZING =
            "EnableAndroidSidePanelManualResizing";
    public static final String ENABLE_ANDROID_SPLIT_VIEW = "EnableAndroidSplitView";
    public static final String ENABLE_BROWSER_WINDOW_INTERFACE_FOR_CUSTOM_TAB_ACTIVITY =
            "EnableBrowserWindowInterfaceForCustomTabActivity";
    public static final String ENABLE_DISCOUNT_INFO_API = "EnableDiscountInfoApi";
    public static final String ENABLE_DOWNLOAD_SAVE_AS_CONTEXT_MENU =
            "EnableDownloadSaveAsContextMenu";
    public static final String ENABLE_DOWNLOAD_SAVE_AS_SYSTEM_FILE_DIALOG =
            "EnableDownloadSaveAsSystemFileDialog";
    public static final String ENABLE_FULLSCREEN_TO_ANY_SCREEN_ANDROID =
            "EnableFullscreenToAnyScreenAndroid";
    public static final String ENABLE_PIX_ACCOUNT_LINKING_NATIVE = "EnablePixAccountLinkingNative";
    public static final String ENABLE_SAVE_PACKAGE_FOR_OFF_THE_RECORD =
            "EnableSavePackageForOffTheRecord";
    public static final String ENABLE_SWIPE_TO_SWITCH_PANE = "EnableSwipeToSwitchPane";
    public static final String ENABLE_TOOLBAR_POSITIONING_IN_RESIZE_MODE =
            "EnableToolbarPositioningInResizeMode";
    public static final String ENABLE_X_AXIS_ACTIVITY_TRANSITION = "EnableXAxisActivityTransition";
    public static final String ENFORCE_INCOGNITO_ISOLATION = "EnforceIncognitoIsolation";
    public static final String EXCLUDE_CHROME_IN_INCOGNITO_SHARE_SHEET =
            "ExcludeChromeInIncognitoShareSheet";
    public static final String FED_CM_IDP_LINKS = "FedCmIdpLinks";
    public static final String FED_CM_PERMISSION_UI_WITH_CONTAINER =
            "FedCmPermissionUiWithContainer";
    public static final String FEED_AUDIO_OVERVIEWS = "FeedAudioOverviews";
    public static final String FEED_CONTAINMENT = "FeedContainment";
    public static final String FEED_CONTAINMENT_CLIP_FIRST_CARD = "FeedContainmentClipFirstCard";
    public static final String FEED_IMAGE_MEMORY_CACHE_SIZE_PERCENTAGE =
            "FeedImageMemoryCacheSizePercentage";
    public static final String FEED_LOADING_PLACEHOLDER = "FeedLoadingPlaceholder";
    public static final String FEED_NULL_ITEM_ANIMATOR_ON_SCROLL_RESTORE =
            "FeedNullItemAnimatorOnScrollRestore";
    public static final String FILLING_PASSWORDS_FROM_ANY_ORIGIN = "FillingPasswordsFromAnyOrigin";
    public static final String FIX_TOOLBAR_HAIRLINE_REGRESSION = "FixToolbarHairlineRegression";
    public static final String FLOATING_PILL_LAYER = "FloatingPillLayer";
    public static final String FLYOUT_IN_BOOKMARKS_BAR = "FlyoutInBookmarksBar";
    public static final String FORCE_TRANSLUCENT_NOTIFICATION_TRAMPOLINE =
            "ForceTranslucentNotificationTrampoline";
    public static final String FORCE_WEB_CONTENTS_DARK_MODE = "WebContentsForceDark";
    public static final String FRE_STRING_CHANGES = "FREStringChanges";
    public static final String FULLSCREEN_INSETS_API_MIGRATION = "FullscreenInsetsApiMigration";
    public static final String FULLSCREEN_INSETS_API_MIGRATION_ON_AUTOMOTIVE =
            "FullscreenInsetsApiMigrationOnAutomotive";
    public static final String FULLSCREEN_VIDEO_PICTURE_IN_PICTURE =
            "FullscreenVideoPictureInPicture";
    public static final String GESTURE_USER_EDUCATION_BACK_SWIPE = "GestureUserEducationBackSwipe";
    public static final String GLIC = "Glic";
    public static final String GLIC_ACTIVITY_HUB = "GlicActivityHub";
    public static final String GLIC_ANDROID_TABLET = "GlicAndroidTablet";
    public static final String GLIC_BACKGROUND_ACTUATION = "GlicBackgroundActuation";
    public static final String GLIC_BACKGROUND_ACTUATION_TAB_GROUP_SYNC =
            "GlicBackgroundActuationTabGroupSync";
    public static final String GLIC_BACKGROUND_TRIGGERING = "GlicBackgroundTriggering";
    public static final String GLIC_NATIVE_FRE_ANDROID = "GlicNativeFreAndroid";
    public static final String GLIC_NO_WEBVIEW = "GlicNoWebview";
    public static final String GLIC_VOICE = "GlicVoice";
    public static final String GMSCORE_BIND_SERVICE_OPTIMIZATION = "GmsCoreBindServiceOptimization";
    public static final String GMS_CORE_ULP = "GmsCoreUlp";
    // TODO(crbug.com/427271320): Remove once internal clank reference in
    // ChromeDataSharingUIDelegatePTTest is removed.
    public static final String GRID_TAB_SWITCHER_SURFACE_COLOR_UPDATE =
            "GridTabSwitcherSurfaceColorUpdate";
    public static final String GROUP_SUGGESTION_SERVICE = "GroupSuggestionService";
    public static final String HASH_PREFIX_REAL_TIME_LOOKUPS =
            "SafeBrowsingHashPrefixRealTimeLookups";
    public static final String HIGH_PRIORITY_SITE_NOTIFICATIONS = "HighPrioritySiteNotifications";
    public static final String HISTORY_PANE_ANDROID = "HistoryPaneAndroid";
    public static final String HOME_BUTTON_REMOVAL = "HomeButtonRemoval";
    public static final String HTTPS_FIRST_BALANCED_MODE = "HttpsFirstBalancedMode";
    public static final String HTTPS_FIRST_DIALOG_UI = "HttpsFirstDialogUi";
    public static final String IGNORE_NEW_INTENTS_DURING_STARTUP = "IgnoreNewIntentsDuringStartup";
    public static final String INCOGNITO_AS_WINDOW_FULL_SCREEN = "IncognitoAsWindowFullScreen";
    public static final String INCOGNITO_MODE_FORCED_ANDROID = "IncognitoModeForcedAndroid";
    public static final String INCOGNITO_SCREENSHOT = "IncognitoScreenshot";
    public static final String INLINE_PDF_V2 = "InlinePdfV2";
    public static final String INLINE_PDF_V2_DOWNLOAD = "InlinePdfV2Download";
    public static final String INLINE_PDF_V2_INCOGNITO = "InlinePdfV2Incognito";
    public static final String IN_APP_UPDATE_FLOW = "InAppUpdateFlow";
    public static final String IN_APP_WINDOW_MANAGER_DEPRECATION = "InAppWindowManagerDeprecation";
    public static final String IPH_BOOKMARK_BAR_VISIBILITY = "IPH_BookmarkBarVisibility";
    public static final String KEYBOARD_ESC_BACK_NAVIGATION = "KeyboardEscBackNavigation";
    public static final String LENS_BYPASS_COMPRESSION_FOR_C2PA = "LensBypassCompressionForC2pa";
    public static final String LENS_OVERLAY_ANDROID = "LensOverlayAndroid";
    public static final String LENS_SEND_RAW_FILE_MEDIA_TYPES = "LensSendRawFileMediaTypes";
    public static final String LINK_HOVER_STATUS_BAR = "LinkHoverStatusBar";
    public static final String LOADING_PREDICTOR_LIMIT_PRECONNECT_SOCKET_COUNT =
            "LoadingPredictorLimitPreconnectSocketCount";
    public static final String LOAD_ALL_TABS_AT_STARTUP = "LoadAllTabsAtStartup";
    public static final String LOCAL_NETWORK_ACCESS = "LocalNetworkAccessChecks";
    public static final String LOCK_TOP_CONTROLS_ON_LARGE_TABLETS_V2 =
            "LockTopControlsOnLargeTabletsV2";
    public static final String LONG_SCREENSHOTS_LENIENT_MEMORY_CHECK =
            "LongScreenshotsLenientMemoryCheck";
    public static final String LONG_SCREENSHOTS_NO_MEMORY_CHECK = "LongScreenshotsNoMemoryCheck";
    public static final String LONG_SCREENSHOTS_NUM_VIEWPORTS = "LongScreenshotsNumViewports";
    public static final String LOOKALIKE_NAVIGATION_URL_SUGGESTIONS_UI =
            "LookalikeUrlNavigationSuggestionsUI";
    public static final String LOW_END_MEMORY_EXPERIMENT = BaseFeatures.LOW_END_MEMORY_EXPERIMENT;
    public static final String MALICIOUS_APK_DOWNLOAD_CHECK = "MaliciousApkDownloadCheck";
    public static final String MAYLAUNCHURL_USES_SEPARATE_STORAGE_PARTITION =
            "MayLaunchUrlUsesSeparateStoragePartition";
    public static final String MEDIA_CAPTURE_NOTIFICATION_REFRESH_MEDIA_TYPES =
            "MediaCaptureNotificationRefreshMediaTypes";
    public static final String MIGRATE_MANAGEMENT_TO_WEBUI_ON_MOBILE =
            "MigrateManagementPageToWebUIOnMobile";
    public static final String MOST_VISITED_TILES_RESELECT = "MostVisitedTilesReselect";
    public static final String MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER =
            "MoveToFrontInLaunchIntentDispatcher";
    public static final String NAVIGATION_LIST_MENU = "NavigationListMenu";
    public static final String NEW_TAB_PAGE_CUSTOMIZATION_THEME_DEBUG =
            "NewTabPageCustomizationThemeDebug";
    // Enabled by syncer::kNewTabPageCustomizationThemeSync on C++ side.
    public static final String NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC =
            "NewTabPageCustomizationThemeSync";
    public static final String NOTIFICATION_PERMISSION_VARIANT = "NotificationPermissionVariant";
    public static final String NOTIFICATION_TRAMPOLINE = "NotificationTrampoline";
    public static final String NOTIFICATION_TRAMPOLINE_NO_NEW_TASK =
            "NotificationTrampolineNoNewTask";
    public static final String NTP_AURORA = "NtpAurora";
    public static final String NTP_AURORA_V2 = "NtpAuroraV2";
    public static final String NTP_CUSTOMIZE_WEBUI_ANDROID = "NtpCustomizeWebUiAndroid";
    public static final String OMAHA_MIN_SDK_VERSION_ANDROID = "OmahaMinSdkVersionAndroid";
    public static final String OMNIBOX_CACHE_SUGGESTION_RESOURCES =
            "OmniboxCacheSuggestionResources";
    public static final String ONE_STEP_AIM_ACCESS = "OneStepAimAccess";
    public static final String ON_DEMAND_BACKGROUND_TAB_CONTEXT_CAPTURE_OPTIMIZATION =
            "OnDemandBackgroundTabContextCaptureOptimization";
    public static final String ON_STARTUP_SETTINGS_UI_DESKTOP = "OnStartupSettingsUiDesktop";
    public static final String ON_STARTUP_WINDOW_POLICY = "OnStartupWindowPolicy";
    public static final String OPEN_DOWNLOAD_IN_FILES_APP_IF_NO_HANDLER_FOUND =
            "OpenDownloadInFilesAppIfNoHandlerFound";
    public static final String OPEN_DOWNLOAD_IN_NEW_TAB = "OpenDownloadInNewTab";
    public static final String OPEN_DOWNLOAD_IN_PREFERRED_APP = "OpenDownloadInPreferredApp";
    public static final String PAGE_CONTENT_PROVIDER = "PageContentProvider";
    public static final String PAGE_INFO_ABOUT_THIS_SITE_MORE_LANGS =
            "PageInfoAboutThisSiteMoreLangs";
    public static final String PAINT_PREVIEW_DEMO = "PaintPreviewDemo";
    public static final String PARTNER_CUSTOMIZATIONS_UMA = "PartnerCustomizationsUma";
    public static final String PASSWORD_SAVE_IN_CONTEXT_ERROR_RESOLUTION =
            "PasswordSaveInContextErrorResolution";
    public static final String PDF_LAUNCHER_ACTIVITY = "PdfLauncherActivity";
    public static final String PDF_REUSE_FRAGMENT = "PdfReuseFragment";
    public static final String PERMISSION_DEDICATED_CPSS_SETTING_ANDROID =
            "PermissionDedicatedCpssSettingAndroid";
    public static final String PERSIST_ACROSS_REBOOTS = "PersistAcrossReboots";
    public static final String PERSIST_ACROSS_REBOOTS_DEBUG_LOGS = "PersistAcrossRebootsDebugLogs";
    public static final String PICTURE_IN_PICTURE_MOVES_TOOLBAR_ANDROID =
            "PictureInPictureMovesToolbarAndroid";
    public static final String PRECONNECT_ON_TAB_CREATION = "PreconnectOnTabCreation";
    public static final String PREPOPULATED_ENGINES_SHADOW_VARIANTS =
            "PrepopulatedEnginesShadowVariants";
    public static final String PRERENDER2 = "Prerender2";
    public static final String PRICE_ANNOTATIONS = "PriceAnnotations";
    public static final String PRICE_CHANGE_MODULE = "PriceChangeModule";
    public static final String PRINT_FALLBACK_TO_PRIMARY_MAIN_FRAME =
            "PrintFallbackToPrimaryMainFrame";
    public static final String PRINT_SELECTION_MENU = "PrintSelectionMenu";
    public static final String PRIVACY_SANDBOX_AD_PRIVACY_UX_DEPRECATION =
            "PrivacySandboxAdPrivacyUxDeprecation";
    public static final String PROTECT_RECENTLY_VISIBLE_TAB = "ProtectRecentlyVisibleTab";
    public static final String PUSH_MESSAGING_DISALLOW_SENDER_IDS =
            "PushMessagingDisallowSenderIDs";
    public static final String QUEUED_COMPOSITOR_WEB_CONTENTS_UPDATES =
            "QueuedCompositorWebContentsUpdates";
    public static final String QUIET_NOTIFICATION_PROMPTS = "QuietNotificationPrompts";
    public static final String READALOUD_AUDIO_OVERVIEWS = "ReadAloudAudioOverviews";
    public static final String READALOUD_IPH_MENU_BUTTON_HIGHLIGHT_CCT =
            "ReadAloudIPHMenuButtonHighlightCCT";
    public static final String READER_MODE_CPA_REENTRY = "ReaderModeCpaReentry";
    public static final String READER_MODE_DELAY_BOTTOM_SHEET_PEEK =
            "ReaderModeDelayBottomSheetPeek";
    public static final String READER_MODE_TOGGLE_LINKS = "ReaderModeToggleLinks";
    public static final String RECOVER_FROM_UNCREATABLE_NATIVE_PAGE =
            "RecoverFromUncreatableNativePage";
    public static final String REENGAGEMENT_NOTIFICATION = "ReengagementNotification";
    public static final String REMOVE_EXTRA_HEADERS_ON_CROSS_ORIGIN_REDIRECT =
            "RemoveExtraHeadersOnCrossOriginRedirect";
    public static final String REPORT_NOTIFICATION_CONTENT_DETECTION_DATA =
            "ReportNotificationContentDetectionData";
    public static final String RESET_NATIVE_POINTER_IN_CREDIT_CARD_AUTH_DIALOG =
            "ResetNativePointerInCreditCardAuthDialog";
    public static final String RESTORE_TAB_GROUPS_ON_FRE = "RestoreTabGroupsOnFre";
    public static final String RFH_HIDDEN_WHEN_HIDDEN_BUT_PAINTING =
            "RFHHiddenWhenHiddenButPainting";
    public static final String SAFETY_FRE_PROMO = "SafetyFrePromo";
    public static final String SAFETY_HUB = "SafetyHub";
    public static final String SAFETY_HUB_DISRUPTIVE_NOTIFICATION_REVOCATION =
            "SafetyHubDisruptiveNotificationRevocation";
    public static final String SAFETY_HUB_LOCAL_PASSWORDS_MODULE = "SafetyHubLocalPasswordsModule";
    public static final String SAFETY_HUB_UNIFIED_PASSWORDS_MODULE =
            "SafetyHubUnifiedPasswordsModule";
    public static final String SAFETY_HUB_WEAK_AND_REUSED_PASSWORDS =
            "SafetyHubWeakAndReusedPasswords";
    public static final String SAFE_BROWSING_EXTENDED_REPORTING_REMOVE_PREF_DEPENDENCY =
            "ExtendedReportingRemovePrefDependency";
    public static final String SCHEDULE_WINDOW_CLEANING = "ScheduleWindowCleaning";
    public static final String SEARCH_SETTINGS_UPDATE_V2 = "SearchSettingsUpdateV2";
    public static final String SEGMENTATION_PLATFORM_ANDROID_HOME_MODULE_RANKER =
            "SegmentationPlatformAndroidHomeModuleRanker";
    public static final String SEGMENTATION_PLATFORM_ANDROID_HOME_MODULE_RANKER_V2 =
            "SegmentationPlatformAndroidHomeModuleRankerV2";
    public static final String SEGMENTATION_PLATFORM_EPHEMERAL_CARD_RANKER =
            "SegmentationPlatformEphemeralCardRanker";
    public static final String SEND_TAB_TO_SELF_DYNAMIC_SHORTCUTS = "SendTabToSelfDynamicShortcuts";
    public static final String SEND_TAB_TO_SELF_MULTI_TAB_SHARE = "SendTabToSelfMultiTabShare";
    public static final String SEND_TAB_TO_SELF_OPEN_NATIVE_APP = "SendTabToSelfOpenNativeApp";
    public static final String SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID =
            "SendTabToSelfSupportAutoOpenInTabGrid";
    public static final String SEND_TAB_TO_SELF_SWITCH_TO_PARENT_ON_BACK =
            "SendTabToSelfSwitchToParentOnBack";
    public static final String SENSITIVE_CONTENT = "SensitiveContent";
    public static final String SENSITIVE_CONTENT_WHILE_SWITCHING_TABS =
            "SensitiveContentWhileSwitchingTabs";
    public static final String SESSION_RESTORE_AFTER_CRASH = "SessionRestoreAfterCrash";
    public static final String SETTINGS_IA_REORGANIZATION = "SettingsIaReorganization";
    public static final String SETTINGS_IN_TAB = "SettingsInTab";
    public static final String SETTINGS_IN_TAB_DESKTOP = "SettingsInTabDesktop";
    public static final String SETTINGS_IN_TAB_URL_NAV = "SettingsInTabUrlNav";
    public static final String SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX =
            "SettingsSearchCollapsibleSearchBox";
    public static final String SHARE_CUSTOM_ACTIONS_IN_CCT = "ShareCustomActionsInCCT";
    public static final String SHOW_BLOCKED_SENSITIVE_DOWNLOAD = "ShowBlockedSensitiveDownload";
    public static final String SHOW_DOWNLOAD_SCANNING_STATE = "ShowDownloadScanningState";
    public static final String SHOW_TAB_LIST_ANIMATIONS = "ShowTabListAnimations";
    public static final String SHOW_WARNINGS_FOR_SUSPICIOUS_NOTIFICATIONS =
            "ShowWarningsForSuspiciousNotifications";
    public static final String SIDE_PANEL_TOP_HAIRLINE_REFACTOR_ANDROID =
            "SidePanelTopHairlineRefactorAndroid";
    public static final String SITE_ISOLATION_ENABLE_MEMORY_THRESHOLD_ANDROID =
            "SiteIsolationEnableMemoryThresholdAndroid";
    public static final String SKIP_DETACHED_TAB_RESIZE_ON_SIZE_CHANGED =
            "SkipDetachedTabResizeOnSizeChanged";
    public static final String SKIP_DUPLICATE_ON_URL_UPDATED = "SkipDuplicateOnUrlUpdated";
    public static final String SMART_SUGGESTION_FOR_LARGE_DOWNLOADS =
            "SmartSuggestionForLargeDownloads";
    public static final String SPLIT_CACHE_BY_NETWORK_ISOLATION_KEY =
            "SplitCacheByNetworkIsolationKey";
    public static final String START_SURFACE_RETURN_TIME = "StartSurfaceReturnTime";
    public static final String SUBMENUS_IN_APP_MENU = "SubmenusInAppMenu";
    public static final String SUBMENUS_IN_APP_MENU_LFF = "SubmenusInAppMenuLff";
    public static final String SUGGESTION_ANSWERS_COLOR_REVERSE = "SuggestionAnswersColorReverse";
    public static final String SUPPRESS_ACCESSIBILITY_ON_DEFERRED_CONTENT_VIEW =
            "SuppressAccessibilityOnDeferredContentView";
    public static final String SYNC_RESTORE_ON_STARTUP_PREF = "SyncRestoreOnStartupPref";
    public static final String SYNC_TRUSTED_VAULT_ERROR_MESSAGE_DURATION =
            "SyncTrustedVaultErrorMessageDuration";
    public static final String TABBED_CCT_IF_ALLOWED_BY_EMBEDDER = "TabbedCctIfAllowedByEmbedder";
    public static final String TABBED_CCT_IF_ENABLED_BY_EMBEDDER = "TabbedCctIfEnabledByEmbedder";
    public static final String TAB_BOTTOM_SHEET = "TabBottomSheet";
    public static final String TAB_BOTTOM_SHEET_EDGE_TO_EDGE = "TabBottomSheetEdgeToEdge";
    public static final String TAB_BOTTOM_SHEET_FULL_HEIGHT = "TabBottomSheetFullHeight";
    public static final String TAB_BOTTOM_SHEET_HALF_HEIGHT = "TabBottomSheetHalfHeight";
    public static final String TAB_BOTTOM_SHEET_RESIZE_WEBVIEW = "TabBottomSheetResizeWebview";
    public static final String TAB_BOTTOM_SHEET_SMOOTH_KEYBOARD_RESIZE =
            "TabBottomSheetSmoothKeyboardResize";
    public static final String TAB_CLOSURE_COMMITTED_METHOD_REFACTOR =
            "TabClosureCommittedMethodRefactor";
    public static final String TAB_GROUP_ACTIONS_SUBMENUS = "TabGroupActionsSubmenus";
    public static final String TAB_GROUP_CONTEXT_MENU_LIVE_TITLE_UPDATE =
            "TabGroupContextMenuLiveTitleUpdate";
    public static final String TAB_SEARCH_FOR_DESKTOP = "TabSearchForDesktop";
    public static final String TAB_SHARING_TOOLBAR_ANDROID = "TabSharingToolbarAndroid";
    public static final String TAB_STATE_ATTRIBUTES_MARK_DIRTY_EAGERLY =
            "TabStateAttributesMarkDirtyEagerly";
    public static final String TAB_STORAGE_SQLITE_PROTOTYPE = "TabStorageSqlitePrototype";
    public static final String TAB_STRIP_LAYOUT_TRANSITION_DEBOUNCE_FIX =
            "TabStripLayoutTransitionDebounceFix";
    public static final String TAB_STRIP_LINK_DRAG_DROP = "TabStripLinkDragDrop";
    public static final String TAB_STRIP_STOP_SPINNER_ON_LOAD_STOP =
            "TabStripStopSpinnerOnLoadStop";
    public static final String TAB_SWITCHER_DRAG_DROP_ANDROID = "TabSwitcherDragDropAndroid";
    public static final String TAB_SWITCHER_GROUP_SUGGESTIONS_ANDROID =
            "TabSwitcherGroupSuggestionsAndroid";
    public static final String TAB_SWITCHER_GROUP_SUGGESTIONS_TEST_MODE_ANDROID =
            "TabSwitcherGroupSuggestionsTestModeAndroid";
    public static final String TAB_SWITCHER_MESSAGES_ON_DESKTOP_WINDOWING_KILL_SWITCH =
            "TabSwitcherMessagesOnDesktopWindowingKillSwitch";
    public static final String TAB_UI_DATA_VIRTUALIZATION = "TabUiDataVirtualization";
    public static final String TAB_WINDOW_MANAGER_REPORT_INDICES_MISMATCH =
            "TabWindowManagerReportIndicesMismatch";
    public static final String TASK_MANAGER_CLANK = "TaskManagerClank";
    public static final String TASK_MANAGER_TOOLBAR = "TaskManagerToolbar";
    public static final String TEST_DEFAULT_DISABLED = "TestDefaultDisabled";
    public static final String TEST_DEFAULT_ENABLED = "TestDefaultEnabled";
    public static final String TEXT_HIGHLIGHT_FULL_LINK = "TextHighlightFullLink";
    public static final String THREE_DOT_MENU_BACK_BUTTON = "ThreeDotMenuBackButton";
    public static final String TIPS_SELF_SERVICE = "TipsSelfService";
    public static final String TOOLBAR_CAPTURE_FIX_FOR_SPAS = "ToolbarCaptureFixForSPAs";
    public static final String TOOLBAR_PHONE_ANIMATION_REFACTOR = "ToolbarPhoneAnimationRefactor";
    public static final String TOOLBAR_PROGRESS_BAR_REFACTOR = "ToolbarProgressBarRefactor";
    public static final String TOOLBAR_SCROLL_ABLATION = "AndroidToolbarScrollAblation";
    public static final String TOOLBAR_SNAPSHOT_REFACTOR = "ToolbarSnapshotRefactor";
    public static final String TOP_TOOLBAR_SCENE_LAYER_SKIP_UPDATE_ON_PROGRESS =
            "TopToolbarSceneLayerSkipUpdateOnProgress";
    public static final String TOUCH_TO_SEARCH_CALLOUT = "TouchToSearchCallout";
    public static final String TRIM_MEMORY_BACKGROUND_IS_SEVERE = "TrimMemoryBackgroundIsSevere";
    public static final String TRUSTED_VAULT_REFRESH_STALE_PRE_ENROLLMENT_KEY =
            "TrustedVaultRefreshStalePreEnrollmentKey";
    public static final String TRUSTED_WEB_ACTIVITY_CONTACTS_DELEGATION =
            "TrustedWebActivityContactsDelegation";
    public static final String TTC = "Ttc";
    public static final String TTC_FRE = "TtcFre";
    public static final String UMA_SESSION_CORRECTNESS_FIXES = "UmaSessionCorrectnessFixes";
    public static final String UNDOABLE_TAB_CLOSURE_REWORK = "UndoableTabClosureRework";
    public static final String UNIVERSAL_KEYBOARD_HANDLING = "UniversalKeyboardHandling";
    public static final String UNIVERSAL_OPT_OUT = "UniversalOptOut";
    public static final String UNIVERSAL_OPT_OUT_SETTINGS = "UniversalOptOutSettings";
    public static final String USER_EDUCATION_AGGRESSIVELY_COOLDOWN_IPHS =
            "UserEducationAggressivelyCooldownIphs";
    public static final String USER_EDUCATION_BLUE_BUBBLE_COOLDOWN_GROUP =
            "UserEducationBlueBubbleCooldownGroup";
    public static final String USER_EDUCATION_ENTERPRISE_POLICY = "UserEducationEnterprisePolicy";
    public static final String USER_EDUCATION_FRAMEWORK = "UserEducationFramework";
    public static final String USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP =
            "UserEducationInterruptiveCooldownGroup";
    public static final String USE_ACTIVITY_MANAGER_FOR_TAB_ACTIVATION =
            "UseActivityManagerForTabActivation";
    public static final String USE_ALTERNATE_HISTORY_SYNC_ILLUSTRATION =
            "UseAlternateHistorySyncIllustration";
    public static final String USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION =
            "UseAppTaskForCustomTabActivation";
    public static final String USE_CHIME_ANDROID_SDK = "UseChimeAndroidSdk";
    public static final String USE_P_LINK_IN_HELP = "UsePLinkInHelp";
    public static final String USE_WEB_UI_BOOKMARKS_ANDROID = "UseWebUiBookmarksAndroid";
    public static final String USE_WEB_UI_NTP_3P_DSE = "UseWebUiNtp3PDSE";
    public static final String USE_WEB_UI_NTP_ANDROID = "UseWebUiNtpAndroid";
    public static final String VERIFY_QWACS = "VerifyQWACs";
    public static final String VERIFY_STARTUP_SIGNIN_STATE = "VerifyStartupSigninState";
    public static final String VIRTUAL_KEYBOARD_LIVE_HEIGHT_ONCE_SETTLED =
            "VirtualKeyboardLiveHeightOnceSettled";
    public static final String VIRTUAL_KEYBOARD_RESIZES_CONTENT_TRANSIENT_OVERSHOOT_FIX =
            "VirtualKeyboardResizesContentTransientOvershootFix";
    public static final String VIRTUAL_KEYBOARD_TRANSIENT_INNER_HEIGHT_FIX =
            "VirtualKeyboardTransientInnerHeightFix";
    public static final String WEB_APK_INSTALL_FAILURE_NOTIFICATION =
            "WebApkInstallFailureNotification";
    public static final String WEB_APK_MIN_SHELL_APK_VERSION = "WebApkMinShellVersion";
    public static final String WEB_APP_NAVIGATION_BAR_THEME_COLOR = "WebAppNavigationBarThemeColor";
    public static final String WEB_APP_SHORT_EDGES_CUTOUT_MODE = "WebAppShortEdgesCutoutMode";
    public static final String WEB_OTP_CROSS_DEVICE_SIMPLE_STRING = "WebOtpCrossDeviceSimpleString";
    public static final String WIDE_SCREEN_FEED_FOR_FOLDABLES = "WideScreenFeedForFoldables";
    public static final String XPLAT_SYNCED_SETUP_THEMES = "XplatSyncedSetupThemes";
    public static final String XSURFACE_METRICS_REPORTING = "XsurfaceMetricsReporting";

    // keep-sorted end
    // LINT.ThenChange(//chrome/browser/flags/android/chrome_feature_list.cc:FeaturesExposedToJava)

    /**
     * This map contains each flag's default value in tests, which is previously a CachedFlag's
     * defaultValueInTests. This is what gets returned when you run {@link
     * ChromeFeatureList#isEnabled(String)} in test builds. It should be in sync with the
     * fieldtrial_testing_config.json.
     */
    static final @Nullable Map<String, Boolean> sFlagsDefaultValuesInTests =
            !BuildConfig.IS_FOR_TEST
                    ? null
                    : Map.ofEntries(
                            Map.entry(ACCOUNT_FOR_SUPPRESSED_KEYBOARD_INSETS, true),
                            Map.entry(ANDROID_THEME_RESOURCE_PROVIDER, false),
                            Map.entry(AVOID_TASK_TRAMPOLINES, true),
                            Map.entry(DEVICE_REAUTH_REFACTOR, true),
                            Map.entry(GMSCORE_BIND_SERVICE_OPTIMIZATION, true),
                            Map.entry(IGNORE_NEW_INTENTS_DURING_STARTUP, true),
                            Map.entry(NTP_AURORA, true),
                            Map.entry(NTP_AURORA_V2, true),
                            Map.entry(UNIVERSAL_KEYBOARD_HANDLING, true));

    // keep-sorted start group_prefixes=["public static final CachedFlag"]
    public static final CachedFlag sAccountPickerDialog =
            newCachedFlag(
                    ACCOUNT_PICKER_DIALOG,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAiOverlayDialog = newCachedFlag(AI_OVERLAY_DIALOG, false);
    public static final CachedFlag sAllocInstanceIdIncreasedDefaultRange =
            newCachedFlag(ALLOC_INSTANCE_ID_INCREASED_DEFAULT_RANGE, /* defaultValue= */ true);
    public static final CachedFlag sAndroidAdaptiveUiTransitions =
            newCachedFlag(
                    ANDROID_ADAPTIVE_UI_TRANSITIONS,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAndroidAnimatedProgressBarInBrowser =
            newCachedFlag(ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER, /* defaultValue= */ false);
    public static final CachedFlag sAndroidApb144Patch1 = newCachedFlag(APB144_PATCH1, true);
    public static final CachedFlag sAndroidApb144Patch2 = newCachedFlag(APB144_PATCH2, true);
    public static final CachedFlag sAndroidApb144Patch3 = newCachedFlag(APB144_PATCH3, true);
    public static final CachedFlag sAndroidApb144Patch4 = newCachedFlag(APB144_PATCH4, true);
    public static final CachedFlag sAndroidApb144Patch6 = newCachedFlag(APB144_PATCH6, true);
    public static final CachedFlag sAndroidApb144Patch7 = newCachedFlag(APB144_PATCH7, true);
    public static final CachedFlag sAndroidApb144Patch8 = newCachedFlag(APB144_PATCH8, true);
    public static final CachedFlag sAndroidAppIntegrationModule =
            newCachedFlag(ANDROID_APP_INTEGRATION_MODULE, true);
    public static final CachedFlag sAndroidAppIntegrationMultiDataSource =
            newCachedFlag(ANDROID_APP_INTEGRATION_MULTI_DATA_SOURCE, true);
    public static final CachedFlag sAndroidAppRatingPrompt =
            newCachedFlag(
                    ANDROID_APP_RATING_PROMPT,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAndroidAutoMintedTwa =
            newCachedFlag(ANDROID_AUTO_MINTED_TWA, false);
    public static final CachedFlag sAndroidAutoProjected =
            newCachedFlag(ANDROID_AUTO_PROJECTED, false);
    public static final CachedFlag sAndroidBottomBar =
            newCachedFlag(ANDROID_BOTTOM_BAR, false, /* defaultValueInTests= */ true);
    public static final CachedFlag sAndroidDesktopWebUiDownloads =
            newCachedFlag(ANDROID_DESKTOP_WEB_UI_DOWNLOADS, /* defaultValue= */ false);
    public static final CachedFlag sAndroidDesktopWebUiHistory =
            newCachedFlag(
                    ANDROID_DESKTOP_WEB_UI_HISTORY,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAndroidElegantTextHeight =
            newCachedFlag(ANDROID_ELEGANT_TEXT_HEIGHT, true);
    public static final CachedFlag sAndroidKeyboardShortcutOpenFile =
            newCachedFlag(ANDROID_KEYBOARD_SHORTCUT_OPEN_FILE, true);
    public static final CachedFlag sAndroidMultiprofile =
            newCachedFlag(ANDROID_MULTIPROFILE, false, /* defaultValueInTests= */ false);
    public static final CachedFlag sAndroidOpenIncognitoAsWindow =
            newCachedFlag(ANDROID_OPEN_INCOGNITO_AS_WINDOW, true);
    public static final CachedFlag sAndroidOpenIncognitoAsWindowRestrictions =
            newCachedFlag(ANDROID_OPEN_INCOGNITO_AS_WINDOW_RESTRICTIONS, true);
    public static final CachedFlag sAndroidPageInfoAsAppMenuItem =
            newCachedFlag(ANDROID_PAGE_INFO_AS_APP_MENU_ITEM, true);
    public static final CachedFlag sAndroidProgressBarCancelOnWindowInvisible =
            newCachedFlag(
                    ANDROID_PROGRESS_BAR_CANCEL_ON_WINDOW_INVISIBLE,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAndroidProgressBarVisualUpdate =
            newCachedFlag(
                    ANDROID_PROGRESS_BAR_VISUAL_UPDATE,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ false);
    public static final CachedFlag sAndroidStartupImprovements =
            newCachedFlag(ANDROID_STARTUP_IMPROVEMENTS, /* defaultValue= */ true);
    public static final CachedFlag sAndroidTabDeclutterDedupeTabIdsKillSwitch =
            newCachedFlag(ANDROID_TAB_DECLUTTER_DEDUPE_TAB_IDS_KILL_SWITCH, true);
    public static final CachedFlag sAndroidTabPersistentStoreActiveTabPrefs =
            newCachedFlag(
                    ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAndroidTabSkipSaveTabsKillswitch =
            newCachedFlag(ANDROID_TAB_SKIP_SAVE_TABS_TASK_KILLSWITCH, true, true);
    public static final CachedFlag sAndroidTabUiRefactor =
            newCachedFlag(ANDROID_TAB_UI_REFACTOR, true);
    public static final CachedFlag sAndroidTabstripStartupCaptureBugFix =
            newCachedFlag(ANDROID_TABSTRIP_STARTUP_CAPTURE_BUG_FIX, true, true);
    public static final CachedFlag sAndroidToolbarCaptureOnDesktop =
            newCachedFlag(ANDROID_TOOLBAR_CAPTURE_ON_DESKTOP, false);
    public static final CachedFlag sAndroidVerticalTabs =
            newCachedFlag(
                    ANDROID_VERTICAL_TABS,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAndroidWindowManagementWebApi =
            newCachedFlag(
                    ANDROID_WINDOW_MANAGEMENT_WEB_API,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAndroidXrImmersivePlayer =
            newCachedFlag(ANDROID_XR_IMMERSIVE_PLAYER, false);
    public static final CachedFlag sAppSpecificHistory = newCachedFlag(APP_SPECIFIC_HISTORY, true);
    public static final CachedFlag sAppSpecificHistoryViewIntent =
            newCachedFlag(APP_SPECIFIC_HISTORY_VIEW_INTENT, true);
    public static final CachedFlag sArchivedTabsTeardown =
            newCachedFlag(ARCHIVED_TABS_TEARDOWN, /* defaultValue= */ false);
    public static final CachedFlag sAsyncFirstFrameDrawn =
            newCachedFlag(
                    ASYNC_FIRST_FRAME_DRAWN,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sAsyncNotificationManager =
            newCachedFlag(ASYNC_NOTIFICATION_MANAGER, false, true);
    public static final CachedFlag sAsyncNotificationManagerForDownload =
            newCachedFlag(ASYNC_NOTIFICATION_MANAGER_FOR_DOWNLOAD, true);
    public static final CachedFlag sAutomotiveBackButtonBarStreamline =
            newCachedFlag(AUTOMOTIVE_BACK_BUTTON_BAR_STREAMLINE, /* defaultValue= */ true);
    public static final CachedFlag sAvoidRecreateOnTouchscreenOrColorModeChange =
            newCachedFlag(
                    AVOID_RECREATE_ON_TOUCHSCREEN_OR_COLOR_MODE_CHANGE, /* defaultValue= */ true);
    public static final CachedFlag sBackGestureReflectsDesktopBehavior =
            newCachedFlag(BACK_GESTURE_REFLECTS_DESKTOP_BEHAVIOR, /* defaultValue= */ true);
    public static final CachedFlag sBackgroundThreadPoolFieldTrial =
            newCachedFlag(
                    BACKGROUND_THREAD_POOL_FIELD_TRIAL,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sBlockIntentsWhileLocked =
            newCachedFlag(BLOCK_INTENTS_WHILE_LOCKED, false);
    public static final CachedFlag sBookmarkPaneAndroid =
            newCachedFlag(BOOKMARK_PANE_ANDROID, false);
    public static final CachedFlag sBookmarkWidgetV2 = newCachedFlag(BOOKMARK_WIDGET_V2, false);
    public static final CachedFlag sBottomControlsJankImprovement =
            newCachedFlag(
                    BOTTOM_CONTROLS_JANK_IMPROVEMENT,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sBottomSheetAsBrowserControls =
            newCachedFlag(BOTTOM_SHEET_AS_BROWSER_CONTROLS, true);
    public static final CachedFlag sBottomSheetOnDesktopWindowing =
            newCachedFlag(BOTTOM_SHEET_ON_DESKTOP_WINDOWING, /* defaultValue= */ true);
    public static final CachedFlag sBrowserControlsDebugging =
            newCachedFlag(BROWSER_CONTROLS_DEBUGGING, false);
    public static final CachedFlag sBrowserControlsHidingToken =
            newCachedFlag(BROWSER_CONTROLS_HIDING_TOKEN, /* defaultValue= */ true);
    public static final CachedFlag sBrowserControlsLockoutDuration =
            newCachedFlag(
                    BROWSER_CONTROLS_LOCKOUT_DURATION,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sCacheIsGoogleSigned =
            newCachedFlag(CACHE_IS_GOOGLE_SIGNED, true, /* defaultValueInTests= */ true);
    public static final CachedFlag sCacheIsMultiInstanceApi31Enabled =
            newCachedFlag(CACHE_IS_MULTI_INSTANCE_API_31_ENABLED, true);
    public static final CachedFlag sCctAlwaysOpenInBrowser =
            newCachedFlag(
                    CCT_ALWAYS_OPEN_IN_BROWSER,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sCctAutoTranslate = newCachedFlag(CCT_AUTO_TRANSLATE, true);
    public static final CachedFlag sCctBlockTouchesDuringEnterAnimation =
            newCachedFlag(CCT_BLOCK_TOUCHES_DURING_ENTER_ANIMATION, true);
    public static final CachedFlag sCctCloseLogging = newCachedFlag(CCT_CLOSE_LOGGING, false);
    public static final CachedFlag sCctDestroyTabWhenModelIsEmpty =
            newCachedFlag(CCT_DESTROY_TAB_WHEN_MODEL_IS_EMPTY, true);
    public static final CachedFlag sCctEarlyInitPowerManager =
            newCachedFlag(
                    CCT_EARLY_INIT_POWER_MANAGER,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sCctFreInSameTask = newCachedFlag(CCT_FRE_IN_SAME_TASK, true);
    public static final CachedFlag sCctGoogleBottomBar =
            newCachedFlag(
                    CCT_GOOGLE_BOTTOM_BAR,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sCctGoogleBottomBarVariantLayouts =
            newCachedFlag(CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS, false);
    public static final CachedFlag sCctIncognitoAvailableToThirdParty =
            newCachedFlag(CCT_INCOGNITO_AVAILABLE_TO_THIRD_PARTY, false);
    public static final CachedFlag sCctNavigationInfoScreenshot =
            newCachedFlag(CCT_NAVIGATION_INFO_SCREENSHOT, false);
    public static final CachedFlag sCctNavigationalPrefetch =
            newCachedFlag(
                    CCT_NAVIGATIONAL_PREFETCH,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sCctOpenInBrowserButtonIfAllowedByEmbedder =
            newCachedFlag(CCT_OPEN_IN_BROWSER_BUTTON_IF_ALLOWED_BY_EMBEDDER, false);
    public static final CachedFlag sCctOpenInBrowserButtonIfEnabledByEmbedder =
            newCachedFlag(CCT_OPEN_IN_BROWSER_BUTTON_IF_ENABLED_BY_EMBEDDER, true);
    public static final CachedFlag sCctPageContentRequestAllowed =
            newCachedFlag(CCT_PAGE_CONTENT_REQUEST_ALLOWED, true);
    public static final CachedFlag sCctPageContentRequestEnabled =
            newCachedFlag(CCT_PAGE_CONTENT_REQUEST_ENABLED, false);
    public static final CachedFlag sCctRealtimeEngagementEventsInBackground =
            newCachedFlag(CCT_REALTIME_ENGAGEMENT_EVENTS_IN_BACKGROUND, true);
    public static final CachedFlag sCctResetTimeoutAllowed =
            newCachedFlag(CCT_RESET_TIMEOUT_ALLOWED, true);
    public static final CachedFlag sCctResetTimeoutSkipConfigurationChanges =
            newCachedFlag(
                    CCT_RESET_TIMEOUT_SKIP_CONFIGURATION_CHANGES,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sCctResizableForThirdParties =
            newCachedFlag(CCT_RESIZABLE_FOR_THIRD_PARTIES, true);
    public static final CachedFlag sCctTabModalDialog = newCachedFlag(CCT_TAB_MODAL_DIALOG, true);
    public static final CachedFlag sCctTabResumption = newCachedFlag(CCT_TAB_RESUMPTION, false);
    public static final CachedFlag sCctVerifySessionCallerUid =
            newCachedFlag(CCT_VERIFY_SESSION_CALLER_UID, true);
    public static final CachedFlag sChromeNativeUrlOverriding =
            newCachedFlag(CHROME_NATIVE_URL_OVERRIDING, BuildConfig.IS_DESKTOP_ANDROID);
    public static final CachedFlag sClampAutomotiveScaling =
            newCachedFlag(CLAMP_AUTOMOTIVE_SCALING, true);
    public static final CachedFlag sClankOmniboxMinimization =
            newCachedFlag(CLANK_OMNIBOX_MINIMIZATION, false);
    public static final CachedFlag sClankStartupLatencyInjection =
            newCachedFlag(CLANK_STARTUP_LATENCY_INJECTION, false);
    public static final CachedFlag sClankStartupTabOptimizations =
            newCachedFlag(
                    CLANK_STARTUP_TAB_OPTIMIZATIONS,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sClearIntentWhenRecreated =
            newCachedFlag(CLEAR_INTENT_WHEN_RECREATED, /* defaultValue= */ false);
    public static final CachedFlag sCommandLineOnNonRooted =
            newCachedFlag(COMMAND_LINE_ON_NON_ROOTED, false);
    public static final CachedFlag sCompositorViewRemeasureFix =
            newCachedFlag(COMPOSITOR_VIEW_REMEASURE_FIX, true);
    public static final CachedFlag sCompositorViewShrinkWhenKeyboardHidden =
            newCachedFlag(COMPOSITOR_VIEW_SHRINK_WHEN_KEYBOARD_HIDDEN, /* defaultValue= */ true);
    public static final CachedFlag sContextMenuCopyVideoFrame =
            newCachedFlag(CONTEXT_MENU_COPY_VIDEO_FRAME_ANDROID, true);
    public static final CachedFlag sContextMenuDownloadVideoFrame =
            newCachedFlag(CONTEXT_MENU_DOWNLOAD_VIDEO_FRAME_ANDROID, true);
    public static final CachedFlag sContextualPanelCloseButton =
            newCachedFlag(CONTEXTUAL_PANEL_CLOSE_BUTTON, true);
    public static final CachedFlag sContextualTasks = newCachedFlag(CONTEXTUAL_TASKS, false);
    public static final CachedFlag sContextualTasksSidePanel =
            newCachedFlag(CONTEXTUAL_TASKS_SIDE_PANEL, false);
    public static final CachedFlag sControlsInBrowser = newCachedFlag(CONTROLS_IN_BROWSER, false);
    public static final CachedFlag sControlsInBrowserToolbarSwipeMock =
            newCachedFlag(CONTROLS_IN_BROWSER_TOOLBAR_SWIPE_MOCK, false);
    public static final CachedFlag sCpaTabGroupingButton =
            newCachedFlag(
                    CONTEXTUAL_PAGE_ACTION_TAB_GROUPING,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sCrossDeviceTabPaneAndroid =
            newCachedFlag(CROSS_DEVICE_TAB_PANE_ANDROID, false);
    public static final CachedFlag sDefaultBrowserPromoEntryPoint =
            newCachedFlag(
                    DEFAULT_BROWSER_PROMO_ENTRY_POINT,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sDeferArchivedTabModelCreation =
            newCachedFlag(
                    DEFER_ARCHIVED_TAB_MODEL_CREATION,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sDensityChangeRecreationRaceFix =
            newCachedFlag(DENSITY_CHANGE_RECREATION_RACE_FIX, /* defaultValue= */ true);
    public static final CachedFlag sDesktopAndroidLinkCapturing =
            newCachedFlag(DESKTOP_ANDROID_LINK_CAPTURING, true);
    public static final CachedFlag sDesktopAndroidTWADeleteBrowserData =
            newCachedFlag(DESKTOP_ANDROID_TWA_DELETE_BROWSER_DATA, false);
    public static final CachedFlag sDesktopAndroidTWADisclosures =
            newCachedFlag(DESKTOP_ANDROID_TWA_DISCLOSURES, true);
    public static final CachedFlag sDesktopAndroidTWADisclosuresHelpLink =
            newCachedFlag(DESKTOP_ANDROID_TWA_DISCLOSURES_HELP_LINK, true);
    public static final CachedFlag sDesktopAndroidWebAppHeaderAppName =
            newCachedFlag(DESKTOP_ANDROID_WEB_APP_HEADER_APP_NAME, true);
    public static final CachedFlag sDestroyOrphanedReparentingTabs =
            newCachedFlag(DESTROY_ORPHANED_REPARENTING_TABS, /* defaultValue= */ true);
    public static final CachedFlag sDisablePartnerHomepageAndroid =
            newCachedFlag(
                    DISABLE_PARTNER_HOMEPAGE_ANDROID,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ false);
    public static final CachedFlag sDocumentPictureInPictureAPI =
            newCachedFlag(DOCUMENT_PICTURE_IN_PICTURE_API, false, /* defaultValueInTests= */ true);
    public static final CachedFlag sEdgeToEdgeAutomotive =
            newCachedFlag(EDGE_TO_EDGE_AUTOMOTIVE, /* defaultValue= */ true);
    public static final CachedFlag sEdgeToEdgeBottomChin =
            newCachedFlag(EDGE_TO_EDGE_BOTTOM_CHIN, /* defaultValue= */ true);
    public static final CachedFlag sEdgeToEdgeEverywhere =
            newCachedFlag(EDGE_TO_EDGE_EVERYWHERE, /* defaultValue= */ true);
    public static final CachedFlag sEdgeToEdgeExtraLogs =
            newCachedFlag(EDGE_TO_EDGE_EXTRA_LOGS, /* defaultValue= */ false);
    public static final CachedFlag sEdgeToEdgeMonitorConfigurations =
            newCachedFlag(EDGE_TO_EDGE_MONITOR_CONFIGURATIONS, /* defaultValue= */ true);
    public static final CachedFlag sEdgeToEdgeTablet =
            newCachedFlag(EDGE_TO_EDGE_TABLET, /* defaultValue= */ true);
    public static final CachedFlag sEdgeToEdgeTopInset =
            newCachedFlag(
                    EDGE_TO_EDGE_TOP_INSET,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sEdgeToEdgeTopPageColorSampling =
            newCachedFlag(EDGE_TO_EDGE_TOP_PAGE_COLOR_SAMPLING, /* defaultValue= */ false);
    public static final CachedFlag sEdgeToEdgeUseBackupNavbarInsets =
            newCachedFlag(EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS, true);
    public static final CachedFlag sEnableAndroidSidePanel =
            newCachedFlag(
                    ENABLE_ANDROID_SIDE_PANEL,
                    /* defaultValue= */ BuildConfig.IS_DESKTOP_ANDROID,
                    // In http://crrev.com/c/7689838, "defaultValueInTests" was set to
                    // true for testing purposes. Detailed reasons are in that CL's commit message.
                    //
                    // However, it caused the flag to be also enabled in non-official or
                    // non-Chrome-branded browser app APKs on _mobile_ Android where there should be
                    // no side panel (see CachedFlag.java for details).
                    //
                    // To avoid affecting non-official or non-Chrome-branded _mobile_ Android in
                    // non-testing environments, we use BuildConfig.IS_FOR_TEST to truly limit the
                    // "true" value in tests.
                    //
                    // In the long-term, this flag will be enabled for all form factors, and the
                    // code behind it should decide whether the side panel UI should appear, based
                    // on factors like window size.
                    /* defaultValueInTests= */ BuildConfig.IS_FOR_TEST);
    public static final CachedFlag sEnableAndroidSidePanelDevFeature =
            newCachedFlag(ENABLE_ANDROID_SIDE_PANEL_DEV_FEATURE, false);
    public static final CachedFlag sEnableAndroidSidePanelLogs =
            newCachedFlag(ENABLE_ANDROID_SIDE_PANEL_LOGS, false);
    public static final CachedFlag sEnableAndroidSidePanelManualResizing =
            newCachedFlag(ENABLE_ANDROID_SIDE_PANEL_MANUAL_RESIZING, true);
    public static final CachedFlag sEnableAndroidSplitView =
            newCachedFlag(
                    ENABLE_ANDROID_SPLIT_VIEW,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sEnableBrowserWindowInterfaceForCustomTabActivity =
            newCachedFlag(
                    ENABLE_BROWSER_WINDOW_INTERFACE_FOR_CUSTOM_TAB_ACTIVITY,
                    /* defaultValue= */ true);
    public static final CachedFlag sEnableFullscreenToAnyScreenAndroid =
            newCachedFlag(ENABLE_FULLSCREEN_TO_ANY_SCREEN_ANDROID, false, true);
    public static final CachedFlag sEnableXAxisActivityTransition =
            newCachedFlag(ENABLE_X_AXIS_ACTIVITY_TRANSITION, false);
    public static final CachedFlag sEnforceIncognitoIsolation =
            newCachedFlag(
                    ENFORCE_INCOGNITO_ISOLATION,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sFixToolbarHairlineRegression =
            newCachedFlag(FIX_TOOLBAR_HAIRLINE_REGRESSION, /* defaultValue= */ true);
    public static final CachedFlag sForceTranslucentNotificationTrampoline =
            newCachedFlag(FORCE_TRANSLUCENT_NOTIFICATION_TRAMPOLINE, false);
    public static final CachedFlag sFullscreenInsetsApiMigration =
            newCachedFlag(FULLSCREEN_INSETS_API_MIGRATION, false);
    public static final CachedFlag sFullscreenInsetsApiMigrationOnAutomotive =
            newCachedFlag(FULLSCREEN_INSETS_API_MIGRATION_ON_AUTOMOTIVE, true);
    public static final CachedFlag sFullscreenVideoPictureInPicture =
            newCachedFlag(FULLSCREEN_VIDEO_PICTURE_IN_PICTURE, true);
    public static final CachedFlag sGestureUserEducationBackSwipe =
            newCachedFlag(
                    GESTURE_USER_EDUCATION_BACK_SWIPE,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sGlic =
            newCachedFlag(GLIC, true, /* defaultValueInTests= */ true);
    public static final CachedFlag sGlicAndroidTablet = newCachedFlag(GLIC_ANDROID_TABLET, false);
    public static final CachedFlag sGlicBackgroundActuation =
            newCachedFlag(GLIC_BACKGROUND_ACTUATION, true);
    public static final CachedFlag sGlicBackgroundActuationTabGroupSync =
            newCachedFlag(GLIC_BACKGROUND_ACTUATION_TAB_GROUP_SYNC, true);
    public static final CachedFlag sGlicBackgroundTriggering =
            newCachedFlag(GLIC_BACKGROUND_TRIGGERING, false);
    public static final CachedFlag sHistoryPaneAndroid =
            newCachedFlag(
                    HISTORY_PANE_ANDROID,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sHomeButtonRemoval =
            newCachedFlag(
                    HOME_BUTTON_REMOVAL,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sInAppUpdateFlow = newCachedFlag(IN_APP_UPDATE_FLOW, false);
    public static final CachedFlag sKeyboardEscBackNavigation =
            newCachedFlag(KEYBOARD_ESC_BACK_NAVIGATION, true);
    public static final CachedFlag sLensBypassCompressionForC2pa =
            newCachedFlag(
                    LENS_BYPASS_COMPRESSION_FOR_C2PA,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sLensSendRawFileMediaTypes =
            newCachedFlag(
                    LENS_SEND_RAW_FILE_MEDIA_TYPES,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sLoadAllTabsAtStartup =
            newCachedFlag(
                    LOAD_ALL_TABS_AT_STARTUP,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sLockTopControlsOnLargeTabletsV2 =
            newCachedFlag(
                    LOCK_TOP_CONTROLS_ON_LARGE_TABLETS_V2,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sMaliciousApkDownloadCheck =
            newCachedFlag(
                    MALICIOUS_APK_DOWNLOAD_CHECK,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sMigrateManagementToWebUIOnMobile =
            newCachedFlag(
                    MIGRATE_MANAGEMENT_TO_WEBUI_ON_MOBILE,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sMostVisitedTilesReselect =
            newCachedFlag(MOST_VISITED_TILES_RESELECT, false);
    public static final CachedFlag sMoveToFrontInLaunchIntentDispatcher =
            newCachedFlag(
                    MOVE_TO_FRONT_IN_LAUNCH_INTENT_DISPATCHER,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sNewTabPageCustomizationThemeSync =
            newCachedFlag(NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC, /* defaultValue= */ false);
    public static final CachedFlag sNotificationTrampoline =
            newCachedFlag(NOTIFICATION_TRAMPOLINE, false);
    public static final CachedFlag sNotificationTrampolineNoNewTask =
            newCachedFlag(NOTIFICATION_TRAMPOLINE_NO_NEW_TASK, true);
    public static final CachedFlag sOnStartupSettingsUiDesktop =
            newCachedFlag(ON_STARTUP_SETTINGS_UI_DESKTOP, /* defaultValue= */ true);
    public static final CachedFlag sOnStartupWindowPolicy =
            newCachedFlag(ON_STARTUP_WINDOW_POLICY, /* defaultValue= */ true);
    public static final CachedFlag sOneStepAimAccess =
            newCachedFlag(
                    ONE_STEP_AIM_ACCESS,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sPaintPreviewDemo = newCachedFlag(PAINT_PREVIEW_DEMO, false);
    public static final CachedFlag sPdfReuseFragment =
            newCachedFlag(
                    PDF_REUSE_FRAGMENT, /* defaultValue= */ false, /* defaultValueInTests= */ true);
    public static final CachedFlag sPersistAcrossReboots =
            newCachedFlag(PERSIST_ACROSS_REBOOTS, true);
    public static final CachedFlag sPersistAcrossRebootsDebugLogs =
            newCachedFlag(PERSIST_ACROSS_REBOOTS_DEBUG_LOGS, false);
    public static final CachedFlag sPictureInPictureMovesToolbarAndroid =
            newCachedFlag(PICTURE_IN_PICTURE_MOVES_TOOLBAR_ANDROID, true);
    public static final CachedFlag sPriceChangeModule = newCachedFlag(PRICE_CHANGE_MODULE, true);
    public static final CachedFlag sProtectRecentlyVisibleTab =
            newCachedFlag(PROTECT_RECENTLY_VISIBLE_TAB, false);
    public static final CachedFlag sQueuedCompositorWebContentsUpdates =
            newCachedFlag(QUEUED_COMPOSITOR_WEB_CONTENTS_UPDATES, true);
    public static final CachedFlag sReportNotificationContentDetectionData =
            newCachedFlag(
                    REPORT_NOTIFICATION_CONTENT_DETECTION_DATA,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sSafetyHubWeakAndReusedPasswords =
            newCachedFlag(SAFETY_HUB_WEAK_AND_REUSED_PASSWORDS, false);
    public static final CachedFlag sSessionRestoreAfterCrash =
            newCachedFlag(SESSION_RESTORE_AFTER_CRASH, true);
    // Do not use this flag directly. Use SettingsInTab.shouldOpenSettingsInTab(), which takes into
    // account both the feature flag and device form factor. defaultValueInTests is true to match
    // the value in fieldtrial_testing_config.json.
    public static final CachedFlag sSettingsInTab =
            newCachedFlag(
                    SETTINGS_IN_TAB, /* defaultValue= */ false, /* defaultValueInTests= */ true);
    public static final CachedFlag sSettingsInTabDesktop =
            newCachedFlag(SETTINGS_IN_TAB_DESKTOP, /* defaultValue= */ true);
    public static final CachedFlag sSettingsInTabUrlNav =
            newCachedFlag(SETTINGS_IN_TAB_URL_NAV, /* defaultValue= */ true);
    public static final CachedFlag sSettingsSearchCollapsibleSearchBox =
            newCachedFlag(SETTINGS_SEARCH_COLLAPSIBLE_SEARCH_BOX, /* defaultValue= */ false);
    public static final CachedFlag sShutdownPreNativeThreadPoolAfterStartup =
            newCachedFlag(
                    BaseFeatures.SHUTDOWN_PRE_NATIVE_THREAD_POOL_AFTER_STARTUP,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sStartSurfaceReturnTime =
            newCachedFlag(START_SURFACE_RETURN_TIME, true);
    public static final CachedFlag sSyncRestoreOnStartupPref =
            newCachedFlag(SYNC_RESTORE_ON_STARTUP_PREF, /* defaultValue= */ true);
    public static final CachedFlag sTabClosureCommittedMethodRefactor =
            newCachedFlag(TAB_CLOSURE_COMMITTED_METHOD_REFACTOR, false);
    public static final CachedFlag sTabGroupActionsSubmenus =
            newCachedFlag(
                    TAB_GROUP_ACTIONS_SUBMENUS,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sTabSharingToolbarAndroid =
            newCachedFlag(
                    TAB_SHARING_TOOLBAR_ANDROID,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sTabStorageSqlitePrototype =
            newCachedFlag(
                    TAB_STORAGE_SQLITE_PROTOTYPE,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sTabStripLayoutTransitionDebounceFix =
            newCachedFlag(TAB_STRIP_LAYOUT_TRANSITION_DEBOUNCE_FIX, /* defaultValue= */ true);
    public static final CachedFlag sTabSwitcherMessagesOnDesktopWindowingKillSwitch =
            newCachedFlag(
                    TAB_SWITCHER_MESSAGES_ON_DESKTOP_WINDOWING_KILL_SWITCH,
                    /* defaultValue= */ true);
    public static final CachedFlag sTabWindowManagerReportIndicesMismatch =
            newCachedFlag(TAB_WINDOW_MANAGER_REPORT_INDICES_MISMATCH, true);
    public static final CachedFlag sTabbedCctIfAllowedByEmbedder =
            newCachedFlag(TABBED_CCT_IF_ALLOWED_BY_EMBEDDER, false);
    public static final CachedFlag sTabbedCctIfEnabledByEmbedder =
            newCachedFlag(TABBED_CCT_IF_ENABLED_BY_EMBEDDER, true);
    public static final CachedFlag sTestDefaultDisabled =
            newCachedFlag(TEST_DEFAULT_DISABLED, false);
    public static final CachedFlag sTestDefaultEnabled = newCachedFlag(TEST_DEFAULT_ENABLED, true);
    public static final CachedFlag sThreeDotMenuBackButton =
            newCachedFlag(
                    THREE_DOT_MENU_BACK_BUTTON,
                    /* defaultValue= */ true,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sToolbarCaptureFixForSPAs =
            newCachedFlag(
                    TOOLBAR_CAPTURE_FIX_FOR_SPAS,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sToolbarPhoneAnimationRefactor =
            newCachedFlag(
                    TOOLBAR_PHONE_ANIMATION_REFACTOR,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ false);
    public static final CachedFlag sToolbarProgressBarRefactor =
            newCachedFlag(
                    TOOLBAR_PROGRESS_BAR_REFACTOR,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ false);
    public static final CachedFlag sToolbarSnapshotRefactor =
            newCachedFlag(
                    TOOLBAR_SNAPSHOT_REFACTOR,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sTouchToSearchCallout =
            newCachedFlag(
                    TOUCH_TO_SEARCH_CALLOUT,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    public static final CachedFlag sTtc = newCachedFlag(TTC, false);
    public static final CachedFlag sUseActivityManagerForTabActivation =
            newCachedFlag(USE_ACTIVITY_MANAGER_FOR_TAB_ACTIVATION, true);
    public static final CachedFlag sUseAppTaskForCustomTabActivation =
            newCachedFlag(USE_APP_TASK_FOR_CUSTOM_TAB_ACTIVATION, /* defaultValue= */ true);
    public static final CachedFlag sUseChimeAndroidSdk =
            newCachedFlag(USE_CHIME_ANDROID_SDK, false);
    public static final CachedFlag sUseWebUiBookmarksAndroid =
            newCachedFlag(USE_WEB_UI_BOOKMARKS_ANDROID, /* defaultValue= */ false);
    public static final CachedFlag sUseWebUiNtp3PDSE =
            newCachedFlag(
                    USE_WEB_UI_NTP_3P_DSE,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ BuildConfig.IS_DESKTOP_ANDROID);
    public static final CachedFlag sUseWebUiNtpAndroid =
            newCachedFlag(USE_WEB_UI_NTP_ANDROID, BuildConfig.IS_DESKTOP_ANDROID);
    public static final CachedFlag sVirtualKeyboardLiveHeightOnceSettled =
            newCachedFlag(VIRTUAL_KEYBOARD_LIVE_HEIGHT_ONCE_SETTLED, false);
    public static final CachedFlag sVirtualKeyboardResizesContentTransientOvershootFix =
            newCachedFlag(VIRTUAL_KEYBOARD_RESIZES_CONTENT_TRANSIENT_OVERSHOOT_FIX, true);
    public static final CachedFlag sVirtualKeyboardTransientInnerHeightFix =
            newCachedFlag(VIRTUAL_KEYBOARD_TRANSIENT_INNER_HEIGHT_FIX, true);
    public static final CachedFlag sWebApkMinShellApkVersion =
            newCachedFlag(WEB_APK_MIN_SHELL_APK_VERSION, true);
    public static final CachedFlag sWebAppShortEdgesCutoutMode =
            newCachedFlag(
                    WEB_APP_SHORT_EDGES_CUTOUT_MODE,
                    /* defaultValue= */ false,
                    /* defaultValueInTests= */ true);
    // keep-sorted end

    public static final List<CachedFlag> sFlagsCachedFullBrowser =
            List.of(
                    // keep-sorted start
                    sAccountPickerDialog,
                    sAiOverlayDialog,
                    sAllocInstanceIdIncreasedDefaultRange,
                    sAndroidAdaptiveUiTransitions,
                    sAndroidAnimatedProgressBarInBrowser,
                    sAndroidApb144Patch1,
                    sAndroidApb144Patch2,
                    sAndroidApb144Patch3,
                    sAndroidApb144Patch4,
                    sAndroidApb144Patch6,
                    sAndroidApb144Patch7,
                    sAndroidApb144Patch8,
                    sAndroidAppIntegrationModule,
                    sAndroidAppIntegrationMultiDataSource,
                    sAndroidAppRatingPrompt,
                    sAndroidAutoMintedTwa,
                    sAndroidAutoProjected,
                    sAndroidBottomBar,
                    sAndroidDesktopWebUiDownloads,
                    sAndroidDesktopWebUiHistory,
                    sAndroidElegantTextHeight,
                    sAndroidKeyboardShortcutOpenFile,
                    sAndroidMultiprofile,
                    sAndroidOpenIncognitoAsWindow,
                    sAndroidOpenIncognitoAsWindowRestrictions,
                    sAndroidPageInfoAsAppMenuItem,
                    sAndroidProgressBarCancelOnWindowInvisible,
                    sAndroidProgressBarVisualUpdate,
                    sAndroidStartupImprovements,
                    sAndroidTabDeclutterDedupeTabIdsKillSwitch,
                    sAndroidTabPersistentStoreActiveTabPrefs,
                    sAndroidTabSkipSaveTabsKillswitch,
                    sAndroidTabUiRefactor,
                    sAndroidTabstripStartupCaptureBugFix,
                    sAndroidToolbarCaptureOnDesktop,
                    sAndroidVerticalTabs,
                    sAndroidWindowManagementWebApi,
                    sAndroidXrImmersivePlayer,
                    sAppSpecificHistory,
                    sAppSpecificHistoryViewIntent,
                    sArchivedTabsTeardown,
                    sAsyncFirstFrameDrawn,
                    sAsyncNotificationManager,
                    sAutomotiveBackButtonBarStreamline,
                    sAvoidRecreateOnTouchscreenOrColorModeChange,
                    sBackGestureReflectsDesktopBehavior,
                    sBackgroundThreadPoolFieldTrial,
                    sBlockIntentsWhileLocked,
                    sBookmarkPaneAndroid,
                    sBookmarkWidgetV2,
                    sBottomControlsJankImprovement,
                    sBottomSheetAsBrowserControls,
                    sBottomSheetOnDesktopWindowing,
                    sBrowserControlsDebugging,
                    sBrowserControlsHidingToken,
                    sBrowserControlsLockoutDuration,
                    sCacheIsGoogleSigned,
                    sCacheIsMultiInstanceApi31Enabled,
                    sCctAlwaysOpenInBrowser,
                    sCctAutoTranslate,
                    sCctBlockTouchesDuringEnterAnimation,
                    sCctCloseLogging,
                    sCctDestroyTabWhenModelIsEmpty,
                    sCctEarlyInitPowerManager,
                    sCctFreInSameTask,
                    sCctGoogleBottomBar,
                    sCctGoogleBottomBarVariantLayouts,
                    sCctIncognitoAvailableToThirdParty,
                    sCctNavigationInfoScreenshot,
                    sCctNavigationalPrefetch,
                    sCctOpenInBrowserButtonIfAllowedByEmbedder,
                    sCctOpenInBrowserButtonIfEnabledByEmbedder,
                    sCctPageContentRequestAllowed,
                    sCctPageContentRequestEnabled,
                    sCctRealtimeEngagementEventsInBackground,
                    sCctResetTimeoutAllowed,
                    sCctResetTimeoutSkipConfigurationChanges,
                    sCctResizableForThirdParties,
                    sCctTabModalDialog,
                    sCctTabResumption,
                    sCctVerifySessionCallerUid,
                    sChromeNativeUrlOverriding,
                    sClampAutomotiveScaling,
                    sClankOmniboxMinimization,
                    sClankStartupLatencyInjection,
                    sClankStartupTabOptimizations,
                    sClearIntentWhenRecreated,
                    sCommandLineOnNonRooted,
                    sCompositorViewRemeasureFix,
                    sCompositorViewShrinkWhenKeyboardHidden,
                    sContextMenuCopyVideoFrame,
                    sContextMenuDownloadVideoFrame,
                    sContextualPanelCloseButton,
                    sContextualTasks,
                    sContextualTasksSidePanel,
                    sControlsInBrowser,
                    sControlsInBrowserToolbarSwipeMock,
                    sCpaTabGroupingButton,
                    sCrossDeviceTabPaneAndroid,
                    sDefaultBrowserPromoEntryPoint,
                    sDeferArchivedTabModelCreation,
                    sDensityChangeRecreationRaceFix,
                    sDesktopAndroidLinkCapturing,
                    sDesktopAndroidTWADeleteBrowserData,
                    sDesktopAndroidTWADisclosures,
                    sDesktopAndroidTWADisclosuresHelpLink,
                    sDesktopAndroidWebAppHeaderAppName,
                    sDestroyOrphanedReparentingTabs,
                    sDisablePartnerHomepageAndroid,
                    sDocumentPictureInPictureAPI,
                    sEdgeToEdgeAutomotive,
                    sEdgeToEdgeBottomChin,
                    sEdgeToEdgeEverywhere,
                    sEdgeToEdgeExtraLogs,
                    sEdgeToEdgeMonitorConfigurations,
                    sEdgeToEdgeTablet,
                    sEdgeToEdgeTopInset,
                    sEdgeToEdgeTopPageColorSampling,
                    sEdgeToEdgeUseBackupNavbarInsets,
                    sEnableAndroidSidePanel,
                    sEnableAndroidSidePanelDevFeature,
                    sEnableAndroidSidePanelLogs,
                    sEnableAndroidSidePanelManualResizing,
                    sEnableAndroidSplitView,
                    sEnableBrowserWindowInterfaceForCustomTabActivity,
                    sEnableFullscreenToAnyScreenAndroid,
                    sEnableXAxisActivityTransition,
                    sEnforceIncognitoIsolation,
                    sFixToolbarHairlineRegression,
                    sForceTranslucentNotificationTrampoline,
                    sFullscreenInsetsApiMigration,
                    sFullscreenInsetsApiMigrationOnAutomotive,
                    sFullscreenVideoPictureInPicture,
                    sGestureUserEducationBackSwipe,
                    sGlic,
                    sGlicAndroidTablet,
                    sGlicBackgroundActuation,
                    sGlicBackgroundActuationTabGroupSync,
                    sGlicBackgroundTriggering,
                    sHistoryPaneAndroid,
                    sHomeButtonRemoval,
                    sInAppUpdateFlow,
                    sKeyboardEscBackNavigation,
                    sLensBypassCompressionForC2pa,
                    sLensSendRawFileMediaTypes,
                    sLoadAllTabsAtStartup,
                    sLockTopControlsOnLargeTabletsV2,
                    sMaliciousApkDownloadCheck,
                    sMigrateManagementToWebUIOnMobile,
                    sMostVisitedTilesReselect,
                    sMoveToFrontInLaunchIntentDispatcher,
                    sNewTabPageCustomizationThemeSync,
                    sNotificationTrampoline,
                    sNotificationTrampolineNoNewTask,
                    sOnStartupSettingsUiDesktop,
                    sOnStartupWindowPolicy,
                    sOneStepAimAccess,
                    sPaintPreviewDemo,
                    sPdfReuseFragment,
                    sPersistAcrossReboots,
                    sPersistAcrossRebootsDebugLogs,
                    sPictureInPictureMovesToolbarAndroid,
                    sPriceChangeModule,
                    sProtectRecentlyVisibleTab,
                    sQueuedCompositorWebContentsUpdates,
                    sReportNotificationContentDetectionData,
                    sSafetyHubWeakAndReusedPasswords,
                    sSessionRestoreAfterCrash,
                    sSettingsInTab,
                    sSettingsInTabDesktop,
                    sSettingsInTabUrlNav,
                    sSettingsSearchCollapsibleSearchBox,
                    sShutdownPreNativeThreadPoolAfterStartup,
                    sStartSurfaceReturnTime,
                    sSyncRestoreOnStartupPref,
                    sTabClosureCommittedMethodRefactor,
                    sTabGroupActionsSubmenus,
                    sTabSharingToolbarAndroid,
                    sTabStorageSqlitePrototype,
                    sTabStripLayoutTransitionDebounceFix,
                    sTabSwitcherMessagesOnDesktopWindowingKillSwitch,
                    sTabWindowManagerReportIndicesMismatch,
                    sTabbedCctIfAllowedByEmbedder,
                    sTabbedCctIfEnabledByEmbedder,
                    sThreeDotMenuBackButton,
                    sToolbarCaptureFixForSPAs,
                    sToolbarPhoneAnimationRefactor,
                    sToolbarProgressBarRefactor,
                    sToolbarSnapshotRefactor,
                    sTouchToSearchCallout,
                    sTtc,
                    sUseActivityManagerForTabActivation,
                    sUseAppTaskForCustomTabActivation,
                    sUseChimeAndroidSdk,
                    sUseWebUiBookmarksAndroid,
                    sUseWebUiNtp3PDSE,
                    sUseWebUiNtpAndroid,
                    sVirtualKeyboardLiveHeightOnceSettled,
                    sVirtualKeyboardResizesContentTransientOvershootFix,
                    sVirtualKeyboardTransientInnerHeightFix,
                    sWebApkMinShellApkVersion,
                    sWebAppShortEdgesCutoutMode
                    // keep-sorted end
                    );

    public static final List<CachedFlag> sFlagsCachedInMinimalBrowser =
            List.of(sAsyncNotificationManagerForDownload);

    public static final List<CachedFlag> sTestCachedFlags =
            List.of(sTestDefaultDisabled, sTestDefaultEnabled);

    public static final Map<String, CachedFlag> sAllCachedFlags =
            CachedFlag.createCachedFlagMap(
                    List.of(
                            sFlagsCachedFullBrowser,
                            sFlagsCachedInMinimalBrowser,
                            sTestCachedFlags));

    // MutableFlagWithSafeDefault instances.
    // keep-sorted start group_prefixes=["public static final MutableFlagWithSafeDefault"]
    public static final MutableFlagWithSafeDefault sActorLiveNotification =
            newMutableFlagWithSafeDefault(ACTOR_LIVE_NOTIFICATION, true);
    public static final MutableFlagWithSafeDefault sActorNotificationIntentRouting =
            newMutableFlagWithSafeDefault(ACTOR_NOTIFICATION_INTENT_ROUTING, true);
    public static final MutableFlagWithSafeDefault sActorSilenceNotificationsAfterFirstWorking =
            newMutableFlagWithSafeDefault(ACTOR_SILENCE_NOTIFICATIONS_AFTER_FIRST_WORKING, false);
    public static final MutableFlagWithSafeDefault sActorStepProgressNotification =
            newMutableFlagWithSafeDefault(ACTOR_STEP_PROGRESS_NOTIFICATION, true);
    public static final MutableFlagWithSafeDefault sAlwaysDrawCompositedToolbarHairline =
            newMutableFlagWithSafeDefault(ALWAYS_DRAW_COMPOSITED_TOOLBAR_HAIRLINE, true);
    public static final MutableFlagWithSafeDefault sAndroidActorTaskTimeout =
            newMutableFlagWithSafeDefault(ANDROID_ACTOR_TASK_TIMEOUT, true);
    public static final MutableFlagWithSafeDefault sAndroidAutofillPrefObserver =
            newMutableFlagWithSafeDefault(ANDROID_AUTOFILL_PREF_OBSERVER, false);
    public static final MutableFlagWithSafeDefault sAndroidBeforeUnloadSupport =
            newMutableFlagWithSafeDefault(ANDROID_BEFORE_UNLOAD_SUPPORT, false);
    public static final MutableFlagWithSafeDefault sAndroidBookmarkBarUiController =
            newMutableFlagWithSafeDefault(ANDROID_BOOKMARK_BAR_UI_CONTROLLER, false);
    public static final MutableFlagWithSafeDefault sAndroidCloseAllTabsRetainsPinnedTabs =
            newMutableFlagWithSafeDefault(ANDROID_CLOSE_ALL_TABS_RETAINS_PINNED_TABS, true);
    public static final MutableFlagWithSafeDefault sAndroidContextMenuDisabledMenuItems =
            newMutableFlagWithSafeDefault(ANDROID_CONTEXT_MENU_DISABLED_MENU_ITEMS, false);
    public static final MutableFlagWithSafeDefault sAndroidHandlePdfInIframe =
            newMutableFlagWithSafeDefault(ANDROID_HANDLE_PDF_IN_IFRAME, false);
    public static final MutableFlagWithSafeDefault sAndroidKeyboardShortcutHints =
            newMutableFlagWithSafeDefault(ANDROID_KEYBOARD_SHORTCUT_HINTS, false);
    public static final MutableFlagWithSafeDefault sAndroidTabDeclutterArchiveOnDesktop =
            newMutableFlagWithSafeDefault(ANDROID_TAB_DECLUTTER_ARCHIVE_ON_DESKTOP, false);
    public static final MutableFlagWithSafeDefault sAndroidTipsNotifications =
            newMutableFlagWithSafeDefault(ANDROID_TIPS_NOTIFICATIONS, true);
    public static final MutableFlagWithSafeDefault sAndroidTipsNotificationsV2 =
            newMutableFlagWithSafeDefault(ANDROID_TIPS_NOTIFICATIONS_V2, false);
    public static final MutableFlagWithSafeDefault sAndroidZoomImmersive =
            newMutableFlagWithSafeDefault(ANDROID_ZOOM_IMMERSIVE, false);
    public static final MutableFlagWithSafeDefault sAutofillCardScanningBugfixes =
            newMutableFlagWithSafeDefault(AUTOFILL_CARD_SCANNING_BUGFIXES, true);
    public static final MutableFlagWithSafeDefault sAuxiliarySearchHistoryDonation =
            newMutableFlagWithSafeDefault(AUXILIARY_SEARCH_HISTORY_DONATION, false);
    public static final MutableFlagWithSafeDefault sBookmarksBarContextMenu =
            newMutableFlagWithSafeDefault(BOOKMARKS_BAR_CONTEXT_MENU, false);
    public static final MutableFlagWithSafeDefault sBookmarksBarNTP =
            newMutableFlagWithSafeDefault(BOOKMARKS_BAR_NTP, false);
    public static final MutableFlagWithSafeDefault sBrowserControlsEarlyResize =
            newMutableFlagWithSafeDefault(BROWSER_CONTROLS_EARLY_RESIZE, false);
    public static final MutableFlagWithSafeDefault sBrowserControlsExtraHideGestures =
            newMutableFlagWithSafeDefault(BROWSER_CONTROLS_EXTRA_HIDE_GESTURES, false);
    public static final MutableFlagWithSafeDefault sBrowserControlsPersistsOnCvh =
            newMutableFlagWithSafeDefault(BROWSER_CONTROLS_PERSISTS_ON_CVH, true);
    public static final MutableFlagWithSafeDefault sBrowserControlsScrollSnapAnimation =
            newMutableFlagWithSafeDefault(BROWSER_CONTROLS_SCROLL_SNAP_ANIMATION, false);
    public static final MutableFlagWithSafeDefault sBrowserControlsSnapOnHeightChange =
            newMutableFlagWithSafeDefault(BROWSER_CONTROLS_SNAP_ON_HEIGHT_CHANGE, true);
    public static final MutableFlagWithSafeDefault sBrowsingHistoryFilterByActor =
            newMutableFlagWithSafeDefault(BROWSING_HISTORY_FILTER_BY_ACTOR, false);
    public static final MutableFlagWithSafeDefault sBrowsingHistoryFilterByDomainV2 =
            newMutableFlagWithSafeDefault(BROWSING_HISTORY_FILTER_BY_DOMAIN_V2, false);
    public static final MutableFlagWithSafeDefault sBrowsingHistoryFilterByTime =
            newMutableFlagWithSafeDefault(BROWSING_HISTORY_FILTER_BY_TIME, false);
    public static final MutableFlagWithSafeDefault sContextualTasksEntryPoints =
            newMutableFlagWithSafeDefault(CONTEXTUAL_TASKS_ENTRY_POINTS, false);
    public static final MutableFlagWithSafeDefault sCriticalActionHistory =
            newMutableFlagWithSafeDefault(CRITICAL_ACTION_HISTORY, false);
    public static final MutableFlagWithSafeDefault sCrossDeviceTaskHandoffPropagateFormFields =
            newMutableFlagWithSafeDefault(CROSS_DEVICE_TASK_HANDOFF_PROPAGATE_FORM_FIELDS, true);
    public static final MutableFlagWithSafeDefault sCrossWindowTabGroupOperations =
            newMutableFlagWithSafeDefault(CROSS_WINDOW_TAB_GROUP_OPERATIONS, true);
    public static final MutableFlagWithSafeDefault sDebugToolbarPositioning =
            newMutableFlagWithSafeDefault(DEBUG_TOOLBAR_POSITIONING, false);
    public static final MutableFlagWithSafeDefault sDedupeMediaRouterSessionRegistration =
            newMutableFlagWithSafeDefault(DEDUPE_MEDIA_ROUTER_SESSION_REGISTRATION, true);
    public static final MutableFlagWithSafeDefault sDefaultBrowserPromoFre =
            newMutableFlagWithSafeDefault(DEFAULT_BROWSER_PROMO_FRE, true);
    public static final MutableFlagWithSafeDefault sDeferDetachedNativePageFreeze =
            newMutableFlagWithSafeDefault(DEFER_DETACHED_NATIVE_PAGE_FREEZE, true);
    public static final MutableFlagWithSafeDefault sDisableGridTabSwitcher =
            newMutableFlagWithSafeDefault(DISABLE_GRID_TAB_SWITCHER, false);
    public static final MutableFlagWithSafeDefault sDownloadToolbarButtonForDesktop =
            newMutableFlagWithSafeDefault(DOWNLOAD_TOOLBAR_BUTTON_FOR_DESKTOP, false);
    public static final MutableFlagWithSafeDefault sEnableSwipeToSwitchPane =
            newMutableFlagWithSafeDefault(ENABLE_SWIPE_TO_SWITCH_PANE, false);
    public static final MutableFlagWithSafeDefault sEnableToolbarPositioningInResizeMode =
            newMutableFlagWithSafeDefault(ENABLE_TOOLBAR_POSITIONING_IN_RESIZE_MODE, true);
    public static final MutableFlagWithSafeDefault sFREStringChanges =
            newMutableFlagWithSafeDefault(FRE_STRING_CHANGES, false);
    public static final MutableFlagWithSafeDefault sFedCmIdpLinks =
            newMutableFlagWithSafeDefault(FED_CM_IDP_LINKS, false);
    public static final MutableFlagWithSafeDefault sFedCmPermissionUiWithContainer =
            newMutableFlagWithSafeDefault(FED_CM_PERMISSION_UI_WITH_CONTAINER, false);
    public static final MutableFlagWithSafeDefault sFloatingPillLayer =
            newMutableFlagWithSafeDefault(FLOATING_PILL_LAYER, false);
    public static final MutableFlagWithSafeDefault sFlyoutInBookmarksBar =
            newMutableFlagWithSafeDefault(FLYOUT_IN_BOOKMARKS_BAR, false);
    public static final MutableFlagWithSafeDefault sGlicActivityHub =
            newMutableFlagWithSafeDefault(GLIC_ACTIVITY_HUB, false);
    public static final MutableFlagWithSafeDefault sGlicNoWebview =
            newMutableFlagWithSafeDefault(GLIC_NO_WEBVIEW, true);
    public static final MutableFlagWithSafeDefault sHighPrioritySiteNotifications =
            newMutableFlagWithSafeDefault(HIGH_PRIORITY_SITE_NOTIFICATIONS, true);
    public static final MutableFlagWithSafeDefault sIncognitoScreenshot =
            newMutableFlagWithSafeDefault(INCOGNITO_SCREENSHOT, false);
    public static final MutableFlagWithSafeDefault sInlinePdfV2 =
            newMutableFlagWithSafeDefault(INLINE_PDF_V2, false);
    public static final MutableFlagWithSafeDefault sInlinePdfV2Download =
            newMutableFlagWithSafeDefault(INLINE_PDF_V2_DOWNLOAD, true);
    public static final MutableFlagWithSafeDefault sInlinePdfV2Incognito =
            newMutableFlagWithSafeDefault(INLINE_PDF_V2_INCOGNITO, false);
    public static final MutableFlagWithSafeDefault sIphBookmarkBarVisibility =
            newMutableFlagWithSafeDefault(IPH_BOOKMARK_BAR_VISIBILITY, false);
    public static final MutableFlagWithSafeDefault sLongScreenshotsNoMemoryCheck =
            newMutableFlagWithSafeDefault(LONG_SCREENSHOTS_NO_MEMORY_CHECK, false);
    public static final MutableFlagWithSafeDefault sLongScreenshotsNumViewports =
            newMutableFlagWithSafeDefault(LONG_SCREENSHOTS_NUM_VIEWPORTS, false);
    public static final MutableFlagWithSafeDefault sMediaCaptureNotificationRefreshMediaTypes =
            newMutableFlagWithSafeDefault(MEDIA_CAPTURE_NOTIFICATION_REFRESH_MEDIA_TYPES, true);
    public static final MutableFlagWithSafeDefault
            sOnDemandBackgroundTabContextCaptureOptimization =
                    newMutableFlagWithSafeDefault(
                            ON_DEMAND_BACKGROUND_TAB_CONTEXT_CAPTURE_OPTIMIZATION, false);
    public static final MutableFlagWithSafeDefault sPdfLauncherActivity =
            newMutableFlagWithSafeDefault(PDF_LAUNCHER_ACTIVITY, false);
    public static final MutableFlagWithSafeDefault sReaderModeDelayBottomSheetPeek =
            newMutableFlagWithSafeDefault(READER_MODE_DELAY_BOTTOM_SHEET_PEEK, false);
    public static final MutableFlagWithSafeDefault sReaderModeToggleLinks =
            newMutableFlagWithSafeDefault(READER_MODE_TOGGLE_LINKS, false);
    public static final MutableFlagWithSafeDefault sRecoverFromUncreatableNativePage =
            newMutableFlagWithSafeDefault(RECOVER_FROM_UNCREATABLE_NATIVE_PAGE, true);
    public static final MutableFlagWithSafeDefault sRemoveExtraHeadersOnCrossOriginRedirect =
            newMutableFlagWithSafeDefault(REMOVE_EXTRA_HEADERS_ON_CROSS_ORIGIN_REDIRECT, true);
    public static final MutableFlagWithSafeDefault sRestoreTabGroupsOnFre =
            newMutableFlagWithSafeDefault(RESTORE_TAB_GROUPS_ON_FRE, false);
    public static final MutableFlagWithSafeDefault sSafetyFrePromo =
            newMutableFlagWithSafeDefault(SAFETY_FRE_PROMO, false);
    public static final MutableFlagWithSafeDefault sScheduleWindowCleaning =
            newMutableFlagWithSafeDefault(SCHEDULE_WINDOW_CLEANING, false);
    public static final MutableFlagWithSafeDefault sSendTabToSelfDynamicShortcuts =
            newMutableFlagWithSafeDefault(SEND_TAB_TO_SELF_DYNAMIC_SHORTCUTS, false);
    public static final MutableFlagWithSafeDefault sSendTabToSelfMultiTabShare =
            newMutableFlagWithSafeDefault(SEND_TAB_TO_SELF_MULTI_TAB_SHARE, false);
    public static final MutableFlagWithSafeDefault sSendTabToSelfOpenNativeApp =
            newMutableFlagWithSafeDefault(SEND_TAB_TO_SELF_OPEN_NATIVE_APP, false);
    public static final MutableFlagWithSafeDefault sSendTabToSelfSupportAutoOpenInTabGrid =
            newMutableFlagWithSafeDefault(SEND_TAB_TO_SELF_SUPPORT_AUTO_OPEN_IN_TAB_GRID, false);
    public static final MutableFlagWithSafeDefault sSendTabToSelfSwitchToParentOnBack =
            newMutableFlagWithSafeDefault(SEND_TAB_TO_SELF_SWITCH_TO_PARENT_ON_BACK, true);
    public static final MutableFlagWithSafeDefault sShowTabListAnimations =
            newMutableFlagWithSafeDefault(SHOW_TAB_LIST_ANIMATIONS, false);
    public static final MutableFlagWithSafeDefault sSidePanelTopHairlineRefactorAndroid =
            newMutableFlagWithSafeDefault(SIDE_PANEL_TOP_HAIRLINE_REFACTOR_ANDROID, false);
    public static final MutableFlagWithSafeDefault sSkipDetachedTabResizeOnSizeChanged =
            newMutableFlagWithSafeDefault(SKIP_DETACHED_TAB_RESIZE_ON_SIZE_CHANGED, true);
    public static final MutableFlagWithSafeDefault sSkipDuplicateOnUrlUpdated =
            newMutableFlagWithSafeDefault(SKIP_DUPLICATE_ON_URL_UPDATED, false);
    public static final MutableFlagWithSafeDefault sTabBottomSheet =
            newMutableFlagWithSafeDefault(TAB_BOTTOM_SHEET, true);
    public static final MutableFlagWithSafeDefault sTabBottomSheetEdgeToEdge =
            newMutableFlagWithSafeDefault(TAB_BOTTOM_SHEET_EDGE_TO_EDGE, false);
    public static final MutableFlagWithSafeDefault sTabBottomSheetFullHeight =
            newMutableFlagWithSafeDefault(TAB_BOTTOM_SHEET_FULL_HEIGHT, false);
    public static final MutableFlagWithSafeDefault sTabBottomSheetHalfHeight =
            newMutableFlagWithSafeDefault(TAB_BOTTOM_SHEET_HALF_HEIGHT, false);
    public static final MutableFlagWithSafeDefault sTabBottomSheetResizeWebview =
            newMutableFlagWithSafeDefault(TAB_BOTTOM_SHEET_RESIZE_WEBVIEW, false);
    public static final MutableFlagWithSafeDefault sTabBottomSheetSmoothKeyboardResize =
            newMutableFlagWithSafeDefault(TAB_BOTTOM_SHEET_SMOOTH_KEYBOARD_RESIZE, true);
    public static final MutableFlagWithSafeDefault sTabSearchForDesktop =
            newMutableFlagWithSafeDefault(TAB_SEARCH_FOR_DESKTOP, false);
    public static final MutableFlagWithSafeDefault sTabStateAttributesMarkDirtyEagerly =
            newMutableFlagWithSafeDefault(TAB_STATE_ATTRIBUTES_MARK_DIRTY_EAGERLY, true);
    public static final MutableFlagWithSafeDefault sTabSwitcherGroupSuggestionsAndroid =
            newMutableFlagWithSafeDefault(TAB_SWITCHER_GROUP_SUGGESTIONS_ANDROID, false);
    public static final MutableFlagWithSafeDefault sTabSwitcherGroupSuggestionsTestModeAndroid =
            newMutableFlagWithSafeDefault(TAB_SWITCHER_GROUP_SUGGESTIONS_TEST_MODE_ANDROID, false);
    public static final MutableFlagWithSafeDefault sTabUiDataVirtualization =
            newMutableFlagWithSafeDefault(TAB_UI_DATA_VIRTUALIZATION, false);
    public static final MutableFlagWithSafeDefault sTipsSelfService =
            newMutableFlagWithSafeDefault(TIPS_SELF_SERVICE, false);
    public static final MutableFlagWithSafeDefault sToolbarScrollAblation =
            newMutableFlagWithSafeDefault(TOOLBAR_SCROLL_ABLATION, false);
    public static final MutableFlagWithSafeDefault sTopToolbarSceneLayerSkipUpdateOnProgress =
            newMutableFlagWithSafeDefault(TOP_TOOLBAR_SCENE_LAYER_SKIP_UPDATE_ON_PROGRESS, false);
    public static final MutableFlagWithSafeDefault sTrimMemoryBackgroundIsSevere =
            newMutableFlagWithSafeDefault(TRIM_MEMORY_BACKGROUND_IS_SEVERE, false);
    public static final MutableFlagWithSafeDefault sTrustedVaultRefreshStalePreEnrollmentKey =
            newMutableFlagWithSafeDefault(TRUSTED_VAULT_REFRESH_STALE_PRE_ENROLLMENT_KEY, true);
    public static final MutableFlagWithSafeDefault sUndoableTabClosureRework =
            newMutableFlagWithSafeDefault(UNDOABLE_TAB_CLOSURE_REWORK, false);
    // Only takes effect while sUserEducationFramework is also enabled.
    public static final MutableFlagWithSafeDefault sUserEducationAggressivelyCooldownIphs =
            newMutableFlagWithSafeDefault(USER_EDUCATION_AGGRESSIVELY_COOLDOWN_IPHS, false);
    // Only takes effect while sUserEducationFramework is also enabled.
    public static final MutableFlagWithSafeDefault sUserEducationBlueBubbleCooldownGroup =
            newMutableFlagWithSafeDefault(USER_EDUCATION_BLUE_BUBBLE_COOLDOWN_GROUP, false);
    // Only takes effect while sUserEducationFramework is also enabled.
    public static final MutableFlagWithSafeDefault sUserEducationEnterprisePolicy =
            newMutableFlagWithSafeDefault(USER_EDUCATION_ENTERPRISE_POLICY, false);
    // Top-level flag for the Android User Education framework. The sUserEducation* sub-flags are
    // only honored while this flag is also enabled, so every caller checks both.
    public static final MutableFlagWithSafeDefault sUserEducationFramework =
            newMutableFlagWithSafeDefault(USER_EDUCATION_FRAMEWORK, false);
    // Only takes effect while sUserEducationFramework is also enabled.
    public static final MutableFlagWithSafeDefault sUserEducationInterruptiveCooldownGroup =
            newMutableFlagWithSafeDefault(USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP, false);
    public static final MutableFlagWithSafeDefault sXplatSyncedSetupThemes =
            newMutableFlagWithSafeDefault(XPLAT_SYNCED_SETUP_THEMES, false);
    // keep-sorted end

    // Parameter names.
    // keep-sorted start group_prefixes=["public static final String"]
    public static final String ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER_FPS_CAP = "fps_cap";
    public static final String ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER_JUMP_TO_COMPLETION_NO_FADE =
            "jump_to_completion_no_fade";
    public static final String
            ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER_JUMP_TO_COMPLETION_WITH_FADE =
                    "jump_to_completion_with_fade";
    public static final String ANDROID_DEVICE_SIGNALS_DISCLAIMER_CLEAR_CONSENT =
            "clear_device_signals_permission_on_startup";
    public static final String ANDROID_THEME_RESOURCE_PROVIDER_FORCE_LIGHT = "force_light_theme";
    public static final String FRE_STRING_CHANGES_PERSONALIZED = "personalized";
    public static final String FRE_STRING_CHANGES_SAFETY = "safety";
    public static final String FRE_STRING_CHANGES_SEAMLESSNESS = "seamlessness";
    public static final String GLIC_NATIVE_FRE_ANDROID_SKELETON_TIMEOUT_MS = "skeleton_timeout_ms";
    public static final String GLIC_NATIVE_FRE_ANDROID_USE_TRAIN_ENTERPRISE_COPY =
            "use_train_enterprise_copy";
    public static final String IPH_BOOKMARK_BAR_VISIBILITY_VARIANT =
            "IPH_BookmarkBarVisibility_x_variant";
    public static final String NTP_AURORA_CHANGE_BUTTON_COLOR = "change_button_color";
    public static final String NTP_AURORA_PADDING_STYLE = "padding_style";
    public static final String NTP_AURORA_V2_ACTION_CHIPS = "action_chips";
    public static final String NTP_AURORA_V2_LAYOUT_TYPE = "layout_type";
    public static final String USE_P_LINK_IN_HELP_HOMEPAGE_CONTEXTS =
            "extra_homepage_help_contexts";
    public static final String XPLAT_SYNCED_SETUP_THEMES_OBSERVATION_ONLY = "observation_only";

    // keep-sorted end

    /**
     * This map contains each parameter's default value, which is previously a CachedFeatureParam's
     * defaultValue. This is what gets returned when you run functions like {@link
     * ChromeFeatureList#getFieldTrialParamByFeatureAsBoolean(String, String)} when the specified
     * parameter does not exist in the field trial. It should be in sync with the native param's
     * default value, if there is a corresponding native param.
     *
     * <p>Params queried through functions like {@link
     * ChromeFeatureList#getParamValueAsBoolean(String, String)} use the default value of the native
     * param, so they should not be added to this map.
     */
    static final Map<String, Map<String, String>> sParamsDefaultValues =
            Map.ofEntries(
                    Map.entry(
                            ANDROID_DEVICE_SIGNALS_DISCLAIMER,
                            Map.of(ANDROID_DEVICE_SIGNALS_DISCLAIMER_CLEAR_CONSENT, "false")),
                    Map.entry(
                            FRE_STRING_CHANGES,
                            Map.ofEntries(
                                    Map.entry(FRE_STRING_CHANGES_PERSONALIZED, "false"),
                                    Map.entry(FRE_STRING_CHANGES_SAFETY, "false"),
                                    Map.entry(FRE_STRING_CHANGES_SEAMLESSNESS, "false"))),
                    Map.entry(
                            GLIC_NATIVE_FRE_ANDROID,
                            Map.ofEntries(
                                    Map.entry(GLIC_NATIVE_FRE_ANDROID_SKELETON_TIMEOUT_MS, "15000"),
                                    Map.entry(
                                            GLIC_NATIVE_FRE_ANDROID_USE_TRAIN_ENTERPRISE_COPY,
                                            "false"))),
                    Map.entry(
                            IPH_BOOKMARK_BAR_VISIBILITY,
                            Map.of(IPH_BOOKMARK_BAR_VISIBILITY_VARIANT, "medium")),
                    Map.entry(USE_P_LINK_IN_HELP, Map.of(USE_P_LINK_IN_HELP_HOMEPAGE_CONTEXTS, "")),
                    Map.entry(
                            XPLAT_SYNCED_SETUP_THEMES,
                            Map.of(XPLAT_SYNCED_SETUP_THEMES_OBSERVATION_ONLY, "false")));

    /**
     * This map contains each parameter's default value in tests. This is what gets returned when
     * you run functions like {@link ChromeFeatureList#getFieldTrialParamByFeatureAsBoolean(String,
     * String)} in test builds. It should be in sync with the fieldtrial_testing_config.json.
     */
    static final @Nullable Map<String, Map<String, String>> sParamsDefaultValuesInTests =
            !BuildConfig.IS_FOR_TEST
                    ? null
                    : Map.ofEntries(
                            Map.entry(
                                    ANDROID_DEVICE_SIGNALS_DISCLAIMER,
                                    Map.of(
                                            ANDROID_DEVICE_SIGNALS_DISCLAIMER_CLEAR_CONSENT,
                                            "false")),
                            Map.entry(
                                    ANDROID_THEME_RESOURCE_PROVIDER,
                                    Map.of(ANDROID_THEME_RESOURCE_PROVIDER_FORCE_LIGHT, "false")),
                            Map.entry(
                                    FRE_STRING_CHANGES,
                                    Map.ofEntries(
                                            Map.entry(FRE_STRING_CHANGES_PERSONALIZED, "true"),
                                            Map.entry(FRE_STRING_CHANGES_SAFETY, "false"),
                                            Map.entry(FRE_STRING_CHANGES_SEAMLESSNESS, "false"))),
                            Map.entry(
                                    GLIC_NATIVE_FRE_ANDROID,
                                    Map.ofEntries(
                                            Map.entry(
                                                    GLIC_NATIVE_FRE_ANDROID_SKELETON_TIMEOUT_MS,
                                                    "15000"),
                                            Map.entry(
                                                    GLIC_NATIVE_FRE_ANDROID_USE_TRAIN_ENTERPRISE_COPY,
                                                    "false"))),
                            Map.entry(
                                    IPH_BOOKMARK_BAR_VISIBILITY,
                                    Map.of(IPH_BOOKMARK_BAR_VISIBILITY_VARIANT, "medium")),
                            Map.entry(
                                    NTP_AURORA,
                                    Map.ofEntries(
                                            Map.entry(NTP_AURORA_CHANGE_BUTTON_COLOR, "true"),
                                            Map.entry(NTP_AURORA_PADDING_STYLE, "3"))),
                            Map.entry(
                                    NTP_AURORA_V2,
                                    Map.ofEntries(
                                            Map.entry(NTP_AURORA_V2_ACTION_CHIPS, "1"),
                                            Map.entry(NTP_AURORA_V2_LAYOUT_TYPE, "0"))),
                            Map.entry(
                                    USE_P_LINK_IN_HELP,
                                    Map.of(USE_P_LINK_IN_HELP_HOMEPAGE_CONTEXTS, "")),
                            Map.entry(
                                    XPLAT_SYNCED_SETUP_THEMES,
                                    Map.of(XPLAT_SYNCED_SETUP_THEMES_OBSERVATION_ONLY, "false")));

    // CachedFeatureParam instances.
    /* Alphabetical order by feature name, arbitrary order by param name: */
    public static final IntCachedFeatureParam sAndroidAnimatedProgressBarFpsCap =
            newIntCachedFeatureParam(
                    ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER,
                    ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER_FPS_CAP,
                    0);
    public static final BooleanCachedFeatureParam sAndroidApbJumpToCompletionWithFade =
            newBooleanCachedFeatureParam(
                    ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER,
                    ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER_JUMP_TO_COMPLETION_WITH_FADE,
                    false);
    public static final BooleanCachedFeatureParam sAndroidApbJumpToCompletionNoFade =
            newBooleanCachedFeatureParam(
                    ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER,
                    ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER_JUMP_TO_COMPLETION_NO_FADE,
                    false);
    public static final BooleanCachedFeatureParam sLockTopControlsForceAdjustHeightOnStartup =
            newBooleanCachedFeatureParam(
                    LOCK_TOP_CONTROLS_ON_LARGE_TABLETS_V2, "adjust_tab_strip_on_startup", true);
    public static final IntCachedFeatureParam sLowMemoryDeviceThresholdMb =
            newIntCachedFeatureParam(
                    LOW_END_MEMORY_EXPERIMENT,
                    "LowMemoryDeviceThresholdMB",
                    SysUtils.LOW_MEMORY_DEVICE_THRESHOLD_MB);

    public static final BooleanCachedFeatureParam sAndroidAppIntegrationModuleShowThirdPartyCard =
            newBooleanCachedFeatureParam(
                    ANDROID_APP_INTEGRATION_MODULE, "show_third_party_card", false);

    public static final BooleanCachedFeatureParam sAndroidAppRatingPromptBypassChecks =
            newBooleanCachedFeatureParam(ANDROID_APP_RATING_PROMPT, "bypass_checks", false);
    public static final BooleanCachedFeatureParam
            sAndroidAppIntegrationMultiDataSourceSkipSchemaCheck =
                    newBooleanCachedFeatureParam(
                            ANDROID_APP_INTEGRATION_MULTI_DATA_SOURCE,
                            "multi_data_source_skip_schema_check",
                            false);
    public static final BooleanCachedFeatureParam
            sAndroidAppIntegrationMultiDataSourceSkipDeviceCheck =
                    newBooleanCachedFeatureParam(
                            ANDROID_APP_INTEGRATION_MULTI_DATA_SOURCE,
                            "multi_data_source_skip_device_check",
                            false);

    // go/keep-sorted start
    public static final BooleanCachedFeatureParam sAndroidBottomBarAlwaysUseFilledGlicIcon =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "always_use_filled_glic_icon", true);
    // Default value of the user's "Toolbar" (bottom toolbar) setting while the user has not
    // touched it. Once the user flips the toggle, their explicit choice wins over this param.
    // Cached because the resulting enablement is read pre-native while the toolbar layout is
    // inflated.
    public static final BooleanCachedFeatureParam sAndroidBottomBarDefaultUserEnabled =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "default_user_enabled", true);
    public static final BooleanCachedFeatureParam sAndroidBottomBarEducationAddressBarIphEnabled =
            newBooleanCachedFeatureParam(
                    ANDROID_BOTTOM_BAR, "education_address_bar_iph_enabled", false);
    public static final BooleanCachedFeatureParam sAndroidBottomBarEducationEnabled =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "education_enabled", true);
    public static final BooleanCachedFeatureParam sAndroidBottomBarEducationGeminiFocused =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "education_gemini_focused", false);
    public static final BooleanCachedFeatureParam sAndroidBottomBarKeepAppMenuInToolbar =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "keep_app_menu_in_toolbar", false);
    // Kill switch for the menu opened by long-pressing empty space on the bottom bar.
    public static final BooleanCachedFeatureParam sAndroidBottomBarLongPressMenuEnabled =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "long_press_menu_enabled", true);
    // Whether the Address bar and Homepage settings rows are moved from MainSettings into
    // Appearance settings on phones and foldables.
    public static final BooleanCachedFeatureParam sAndroidBottomBarMoveToolbarSettingsToAppearance =
            newBooleanCachedFeatureParam(
                    ANDROID_BOTTOM_BAR, "move_toolbar_settings_to_appearance", true);
    public static final BooleanCachedFeatureParam sAndroidBottomBarNtpScrollOffEnabled =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "ntp_scroll_off_enabled", true);
    // Saves each experiment user's initial default_user_enabled value so a later launch with the
    // opposite default does not flip the bottom bar for users who already saw education. Defaults
    // to true so the first start on an updated build saves the default before this param is cached.
    // The Finch launch config sets this param to false and keeps both education_enabled and
    // IPH_AndroidBottomBarEducation enabled so pending users who never saw education can be
    // released.
    // TODO(crbug.com/582747594): Remove once AndroidBottomBar is enabled by default.
    public static final BooleanCachedFeatureParam sAndroidBottomBarPinDefaultUserEnabled =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "pin_default_user_enabled", true);
    public static final BooleanCachedFeatureParam
            sAndroidBottomBarRemoveTopPaddingForBottomOmnibox =
                    newBooleanCachedFeatureParam(
                            ANDROID_BOTTOM_BAR, "remove_top_padding_for_bottom_omnibox", true);
    public static final BooleanCachedFeatureParam sAndroidBottomBarShowBottomBarOnGts =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "show_bottom_bar_on_gts", false);
    public static final BooleanCachedFeatureParam sAndroidBottomBarShowGlicSettingToggle =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "show_glic_setting_toggle", true);
    // Whether the "Toolbar" (bottom toolbar) switch is offered in Appearance settings. Only
    // consulted when the bottom bar is eligible; a disabled AndroidBottomBar flag always hides the
    // switch. Cached to match sAndroidBottomBarDefaultUserEnabled.
    public static final BooleanCachedFeatureParam sAndroidBottomBarShowSettingsToggle =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "show_settings_toggle", true);
    public static final BooleanCachedFeatureParam sAndroidBottomBarShowUpdateBadge =
            newBooleanCachedFeatureParam(ANDROID_BOTTOM_BAR, "show_update_badge", true);
    // Kill switch for saved bottom bar defaults (see sAndroidBottomBarPinDefaultUserEnabled). When
    // false, saved defaults are ignored and users without an explicit setting follow
    // default_user_enabled.
    // TODO(crbug.com/582747594): Remove along with the BottomBarConfigUtils.DefaultPinState reader.
    public static final BooleanCachedFeatureParam sAndroidBottomBarUsePinnedDefaultUserEnabled =
            newBooleanCachedFeatureParam(
                    ANDROID_BOTTOM_BAR, "use_pinned_default_user_enabled", true);
    public static final IntCachedFeatureParam sAndroidBottomBarHeightDp =
            newIntCachedFeatureParam(ANDROID_BOTTOM_BAR, "bottom_bar_height_dp", 56);
    // go/keep-sorted end

    public static final BooleanCachedFeatureParam sAndroidVerticalTabsBlockDrawOnColdStart =
            newBooleanCachedFeatureParam(
                    ANDROID_VERTICAL_TABS, "block_draw_on_cold_start", /* defaultValue= */ true);

    public static final BooleanCachedFeatureParam sAndroidVerticalTabsEnableByDefault =
            newBooleanCachedFeatureParam(
                    ANDROID_VERTICAL_TABS, "enable_by_default", /* defaultValue= */ false);

    public static final BooleanCachedFeatureParam sAndroidVerticalTabsMultiTabDrag =
            newBooleanCachedFeatureParam(
                    ANDROID_VERTICAL_TABS, "multi_tab_drag", /* defaultValue= */ false);

    public static final IntCachedFeatureParam sBackgroundThreadPoolFieldTrialConfig =
            newIntCachedFeatureParam(BACKGROUND_THREAD_POOL_FIELD_TRIAL, "config", 4);

    public static final IntCachedFeatureParam sBrowserControlsLockoutFullscreenLoadDelayMs =
            newIntCachedFeatureParam(
                    BROWSER_CONTROLS_LOCKOUT_DURATION,
                    "fullscreen_load_delay_ms",
                    /* defaultValue= */ 3000);
    public static final IntCachedFeatureParam sBrowserControlsLockoutMinimumShowDurationMs =
            newIntCachedFeatureParam(
                    BROWSER_CONTROLS_LOCKOUT_DURATION,
                    "minimum_show_duration_ms",
                    /* defaultValue= */ 3000);

    public static final IntCachedFeatureParam sClampAutomotiveScalingMaxScalingPercentage =
            newIntCachedFeatureParam(
                    CLAMP_AUTOMOTIVE_SCALING, "max_automotive_scaling_percentage", 150);

    /**
     * Parameter that lists a pipe ("|") separated list of package names from which the {@link
     * EXTRA_AUTO_TRANSLATE_LANGUAGE} should be allowed. This defaults to a single list item
     * consisting of the package name of the Android Google Search App.
     */
    public static final StringCachedFeatureParam sCctAutoTranslatePackageNamesAllowlist =
            newStringCachedFeatureParam(
                    CCT_AUTO_TRANSLATE,
                    "package_names_allowlist",
                    "com.google.android.googlequicksearchbox");

    /**
     * Parameter that, if true, indicates that the {@link EXTRA_AUTO_TRANSLATE_LANGUAGE} should be
     * automatically allowed from any first party package name.
     */
    public static final BooleanCachedFeatureParam sCctAutoTranslateAllowAllFirstParties =
            newBooleanCachedFeatureParam(CCT_AUTO_TRANSLATE, "allow_all_first_parties", false);

    // Devices from this OEM--and potentially others--sometimes crash when we call
    // `Activity#enterPictureInPictureMode` on Android R. So, we disable the feature on those
    // devices. See: https://crbug.com/41492145.
    public static final StringCachedFeatureParam
            sCctMinimizedEnabledByDefaultManufacturerExcludeList =
                    newStringCachedFeatureParam(
                            CCT_MINIMIZED_ENABLED_BY_DEFAULT,
                            "manufacturer_exclude_list",
                            "xiaomi");

    public static final BooleanCachedFeatureParam
            sDisablePartnerHomepageAndroidApplyToAllCountries =
                    newBooleanCachedFeatureParam(
                            DISABLE_PARTNER_HOMEPAGE_ANDROID, "apply_to_all_countries", false);

    public static final BooleanCachedFeatureParam sDisablePartnerHomepageAndroidForZeroTabs =
            newBooleanCachedFeatureParam(
                    DISABLE_PARTNER_HOMEPAGE_ANDROID,
                    "disable_partner_homepage_android_for_zero_tabs",
                    false);

    /**
     * A cached parameter used for specifying the height of the Google Bottom Bar in DP, when its
     * variant is NO_VARIANT.
     */
    public static final IntCachedFeatureParam sCctGoogleBottomBarNoVariantHeightDp =
            newIntCachedFeatureParam(
                    CCT_GOOGLE_BOTTOM_BAR, "google_bottom_bar_no_variant_height_dp", 64);

    /**
     * A cached parameter representing the order of Google Bottom Bar buttons based on experiment
     * configuration.
     */
    public static final StringCachedFeatureParam sCctGoogleBottomBarButtonList =
            newStringCachedFeatureParam(CCT_GOOGLE_BOTTOM_BAR, "google_bottom_bar_button_list", "");

    /**
     * A cached parameter used for specifying the height of the Google Bottom Bar in DP, when its
     * variant is SINGLE_DECKER.
     */
    public static final IntCachedFeatureParam
            sCctGoogleBottomBarVariantLayoutsSingleDeckerHeightDp =
                    newIntCachedFeatureParam(
                            CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS,
                            "google_bottom_bar_single_decker_height_dp",
                            62);

    /**
     * A cached parameter representing the Google Bottom Bar layout variants value based on
     * experiment configuration.
     */
    public static final IntCachedFeatureParam sCctGoogleBottomBarVariantLayoutsVariantLayout =
            newIntCachedFeatureParam(
                    CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS,
                    "google_bottom_bar_variant_layout",
                    1 /* GoogleBottomBarVariantLayoutType.DOUBLE_DECKER */);

    /**
     * A cached boolean parameter to decide whether to check if Google is Chrome's default search
     * engine.
     */
    public static final BooleanCachedFeatureParam
            sCctGoogleBottomBarVariantLayoutsGoogleDseCheckEnabled =
                    newBooleanCachedFeatureParam(
                            CCT_GOOGLE_BOTTOM_BAR_VARIANT_LAYOUTS,
                            "google_bottom_bar_variant_is_google_default_search_engine_check_enabled",
                            false);

    /**
     * A cached parameter representing the timeout minutes for CustomTabs. If set to a positive
     * value, this value will be used as the timeout minutes instead of the embedder value. Used for
     * override/testing purposes.
     */
    public static final IntCachedFeatureParam sCctResetTimeoutMinutesOverride =
            newIntCachedFeatureParam(CCT_RESET_TIMEOUT_ALLOWED, "reset_timeout_mins_override", 0);

    public static final IntCachedFeatureParam sCctResetMinimumTimeoutMinutesAllowed =
            newIntCachedFeatureParam(
                    CCT_RESET_TIMEOUT_ALLOWED, "minimum_reset_timeout_mins_allowed", 30);

    public static final StringCachedFeatureParam sCctResizableForThirdPartiesAllowlistEntries =
            newStringCachedFeatureParam(CCT_RESIZABLE_FOR_THIRD_PARTIES, "allowlist_entries", "");
    public static final StringCachedFeatureParam sCctResizableForThirdPartiesDenylistEntries =
            newStringCachedFeatureParam(CCT_RESIZABLE_FOR_THIRD_PARTIES, "denylist_entries", "");
    public static final StringCachedFeatureParam sCctResizableForThirdPartiesDefaultPolicy =
            newStringCachedFeatureParam(
                    CCT_RESIZABLE_FOR_THIRD_PARTIES, "default_policy", "use-denylist");

    /**
     * Arm selector for {@link #CLANK_OMNIBOX_MINIMIZATION}: "hide_on_same_origin_nav" or
     * "minimize_omnibox".
     */
    public static final StringCachedFeatureParam sClankOmniboxMinimizationArm =
            newStringCachedFeatureParam(
                    CLANK_OMNIBOX_MINIMIZATION, "arm", "hide_on_same_origin_nav");

    /**
     * Delay in ms before revealing the Omnibox on slow loads for the "hide_on_same_origin_nav" arm.
     */
    public static final IntCachedFeatureParam sClankOmniboxMinimizationFallbackShowAfterMs =
            newIntCachedFeatureParam(CLANK_OMNIBOX_MINIMIZATION, "fallback_show_after_ms", 1000);

    /**
     * Whether to suppress pull-to-refresh until the Omnibox is fully revealed for the
     * "hide_on_same_origin_nav" arm.
     */
    public static final BooleanCachedFeatureParam
            sClankOmniboxMinimizationSuppressPullToRefreshReveal =
                    newBooleanCachedFeatureParam(
                            CLANK_OMNIBOX_MINIMIZATION, "suppress_pull_to_refresh_reveal", true);

    /** Compact toolbar height in dp for the "minimize_omnibox" arm. */
    public static final IntCachedFeatureParam sClankOmniboxMinimizationMiniToolbarHeightDp =
            newIntCachedFeatureParam(CLANK_OMNIBOX_MINIMIZATION, "mini_toolbar_height_dp", 44);

    /**
     * A cached parameter representing the amount of latency to inject during Clank startup based on
     * experiment configuration.
     */
    public static final IntCachedFeatureParam sClankStartupLatencyInjectionAmountMs =
            newIntCachedFeatureParam(
                    CLANK_STARTUP_LATENCY_INJECTION, "latency_injection_amount_millis", 0);

    /*
    A cached param that determines whether we show the menu item (entry point) in the app menu
    (3-dot menu).
    */
    public static final BooleanCachedFeatureParam sDefaultBrowserPromoEntryPointShowAppMenu =
            newBooleanCachedFeatureParam(
                    DEFAULT_BROWSER_PROMO_ENTRY_POINT, "show_app_menu_item", true);

    public static final BooleanCachedFeatureParam
            sNewTabPageCustomizationThemeDebugShowColorPicker =
                    newBooleanCachedFeatureParam(
                            NEW_TAB_PAGE_CUSTOMIZATION_THEME_DEBUG, "show_color_picker", false);

    public static final BooleanCachedFeatureParam
            sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet =
                    newBooleanCachedFeatureParam(
                            NEW_TAB_PAGE_CUSTOMIZATION_THEME_DEBUG,
                            "force_show_tip_bottom_sheet",
                            false);

    /** The time duration limit to refresh NTP's background. */
    public static final IntCachedFeatureParam
            sNewTabPageCustomizationThemeDebugDailyRefreshThresholdMs =
                    newIntCachedFeatureParam(
                            NEW_TAB_PAGE_CUSTOMIZATION_THEME_DEBUG,
                            "daily_refresh_threshold_ms",
                            (int) TimeUtils.MILLISECONDS_PER_DAY); // 1 day in milliseconds.

    public static final StringCachedFeatureParam sEdgeToEdgeUseBackupNavbarInsetsOemMinVersions =
            newStringCachedFeatureParam(
                    EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS,
                    "e2e_backup_navbar_insets_oem_min_versions",
                    "");

    // Default to false to match the RefactorOnly arm in fieldtrial_testing_config.json, since
    // BooleanCachedFeatureParam does not have a separate defaultValueInTests parameter. Note that
    // this means the plain "Enabled" option in chrome://flags/#edge-to-edge-top-inset (without
    // parameters) only enables the refactor arm. Switch back to true when the testing config
    // moves to the full top-inset arm.
    public static final BooleanCachedFeatureParam sEdgeToEdgeTopInsetEnableTopEdgeToEdge =
            newBooleanCachedFeatureParam(EDGE_TO_EDGE_TOP_INSET, "enable_top_edge_to_edge", false);

    public static final StringCachedFeatureParam sEdgeToEdgeUseBackupNavbarInsetsOemList =
            newStringCachedFeatureParam(
                    EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS, "e2e_backup_navbar_insets_oem_list", "");

    public static final BooleanCachedFeatureParam sEdgeToEdgeUseBackupNavbarInsetsUseGestures =
            newBooleanCachedFeatureParam(
                    EDGE_TO_EDGE_USE_BACKUP_NAVBAR_INSETS, "use_gesture_insets", false);

    public static final IntCachedFeatureParam sEdgeToEdgeTabletInvisibleBottomChinMinWidth =
            newIntCachedFeatureParam(
                    EDGE_TO_EDGE_TABLET, "e2e_tablet_invisible_bottom_chin_min_width", -1);

    public static final IntCachedFeatureParam sEdgeToEdgeTabletMinWidthThreshold =
            newIntCachedFeatureParam(EDGE_TO_EDGE_TABLET, "e2e_tablet_width_threshold", -1);

    public static final BooleanCachedFeatureParam sEnableAndroidSidePanelDisableAnimations =
            newBooleanCachedFeatureParam(ENABLE_ANDROID_SIDE_PANEL, "disable_animations", false);

    public static final IntCachedFeatureParam sGestureUserEducationPageDelay =
            newIntCachedFeatureParam(
                    GESTURE_USER_EDUCATION_BACK_SWIPE, "gesture-user-education-page-delay", 4000);

    public static final BooleanCachedFeatureParam sGlicShowTaskInProgressSnackbar =
            newBooleanCachedFeatureParam(GLIC, "show_task_in_progress_snackbar", true);

    public static final BooleanCachedFeatureParam sGlicBackgroundActuationRequireNotifications =
            newBooleanCachedFeatureParam(
                    GLIC_BACKGROUND_ACTUATION, "require_notifications", /* defaultValue= */ true);

    public static final BooleanCachedFeatureParam sHomeButtonRemovalApplyToAllCountries =
            newBooleanCachedFeatureParam(HOME_BUTTON_REMOVAL, "apply_to_all_countries", false);

    public static final BooleanCachedFeatureParam sHomeButtonRemovalEverywhere =
            newBooleanCachedFeatureParam(
                    HOME_BUTTON_REMOVAL, "remove_home_button_everywhere", false);

    public static final BooleanCachedFeatureParam sHomeButtonRemovalKeepOnNtp =
            newBooleanCachedFeatureParam(HOME_BUTTON_REMOVAL, "keep_home_button_on_ntp", false);

    // This flag sets the default of "Homepage" to false in Chrome setting on android desktops.
    public static final BooleanCachedFeatureParam
            sHomeButtonRemovalSetDefaultToFalseOnHomepageOnDesktop =
                    newBooleanCachedFeatureParam(
                            HOME_BUTTON_REMOVAL,
                            "set_default_to_false_on_homepage_on_desktop",
                            true);

    public static final StringCachedFeatureParam sInAppUpdateRestartMode =
            newStringCachedFeatureParam(IN_APP_UPDATE_FLOW, "restart_mode", "snackbar");

    public static final BooleanCachedFeatureParam sMaliciousApkDownloadCheckTelemetryOnly =
            newBooleanCachedFeatureParam(MALICIOUS_APK_DOWNLOAD_CHECK, "telemetry_only", false);
    public static final BooleanCachedFeatureParam sMostVisitedTilesReselectLaxSchemeHost =
            newBooleanCachedFeatureParam(MOST_VISITED_TILES_RESELECT, "lax_scheme_host", false);
    public static final BooleanCachedFeatureParam sMostVisitedTilesReselectLaxRef =
            newBooleanCachedFeatureParam(MOST_VISITED_TILES_RESELECT, "lax_ref", false);
    public static final BooleanCachedFeatureParam sMostVisitedTilesReselectLaxQuery =
            newBooleanCachedFeatureParam(MOST_VISITED_TILES_RESELECT, "lax_query", false);
    public static final BooleanCachedFeatureParam sMostVisitedTilesReselectLaxPath =
            newBooleanCachedFeatureParam(MOST_VISITED_TILES_RESELECT, "lax_path", false);
    public static final IntCachedFeatureParam sNotificationTrampolineLongJobDurationMs =
            newIntCachedFeatureParam(NOTIFICATION_TRAMPOLINE, "long_job_duration_millis", 8 * 1000);
    public static final IntCachedFeatureParam sNotificationTrampolineNormalJobDurationMs =
            newIntCachedFeatureParam(
                    NOTIFICATION_TRAMPOLINE, "normal_job_duration_millis", 1 * 1000);
    public static final IntCachedFeatureParam sNotificationTrampolineImmediateJobDurationMs =
            newIntCachedFeatureParam(NOTIFICATION_TRAMPOLINE, "minimum_job_duration_millis", 10);
    public static final IntCachedFeatureParam sNotificationTrampolineTimeoutPriorNativeInitMs =
            newIntCachedFeatureParam(
                    NOTIFICATION_TRAMPOLINE, "timeout_in_millis_prior_native_init", 5 * 1000);
    public static final IntCachedFeatureParam sOmahaMinSdkVersionMinSdkVersion =
            newIntCachedFeatureParam(OMAHA_MIN_SDK_VERSION_ANDROID, "min_sdk_version", -1);

    public static final BooleanCachedFeatureParam
            sPriceChangeModuleSkipShoppingPersistedTabDataDelayedInit =
                    newBooleanCachedFeatureParam(
                            PRICE_CHANGE_MODULE,
                            "skip_shopping_persisted_tab_data_delayed_initialization",
                            true);

    public static final IntCachedFeatureParam sReadAloudAudioOverviewsSpeedAdditionPercentage =
            newIntCachedFeatureParam(
                    READALOUD_AUDIO_OVERVIEWS,
                    "read_aloud_audio_overviews_speed_addition_percentage",
                    10);

    public static final StringCachedFeatureParam sReadAloudAudioOverviewsSupportedLanguages =
            newStringCachedFeatureParam(
                    READALOUD_AUDIO_OVERVIEWS,
                    "read_aloud_audio_overviews_supported_languages",
                    "en");

    /**
     * Experiment arm selector for {@link #SETTINGS_IA_REORGANIZATION}: "direction_1" (default),
     * "direction_2" or "direction_3".
     */
    public static final StringCachedFeatureParam sSettingsIaReorganizationArm =
            newStringCachedFeatureParam(SETTINGS_IA_REORGANIZATION, "arm", "direction_1");

    public static final BooleanCachedFeatureParam sShouldConsiderLanguageInOverviewReadability =
            newBooleanCachedFeatureParam(
                    READALOUD_AUDIO_OVERVIEWS,
                    "read_aloud_audio_overviews_should_consider_language_in_overview_readability",
                    true);

    // Default arm is 4 (ANIMATED_ILLUSTRATION defined in FirstRunUtils.SafetyFrePromoArm).
    public static final IntCachedFeatureParam sSafetyFrePromoArm =
            newIntCachedFeatureParam(SAFETY_FRE_PROMO, "safety_fre_promo_arm", 4);

    public static final IntCachedFeatureParam sStartSurfaceReturnTimeTabletSecs =
            newIntCachedFeatureParam(
                    START_SURFACE_RETURN_TIME,
                    "start_surface_return_time_on_tablet_seconds",
                    14400); // 4 hours

    public static final StringCachedFeatureParam sTabStorageSqlitePrototypePhase =
            newStringCachedFeatureParam(TAB_STORAGE_SQLITE_PROTOTYPE, "phase", "");

    public static final BooleanCachedFeatureParam sTabbedCctEnableSearchBar =
            newBooleanCachedFeatureParam(
                    TABBED_CCT_IF_ENABLED_BY_EMBEDDER, "enable_search_bar", true);
    public static final BooleanCachedFeatureParam sTabbedCctShowExpiryBanner =
            newBooleanCachedFeatureParam(
                    TABBED_CCT_IF_ENABLED_BY_EMBEDDER, "show_expiry_banner", false);

    public static final IntCachedFeatureParam
            sTabWindowManagerReportIndicesMismatchTimeDiffThresholdMs =
                    newIntCachedFeatureParam(
                            TAB_WINDOW_MANAGER_REPORT_INDICES_MISMATCH,
                            "activity_creation_timestamp_diff_threshold_ms",
                            1000);

    /** Always register to push notification service. */
    public static final BooleanCachedFeatureParam sUseChimeAndroidSdkAlwaysRegister =
            newBooleanCachedFeatureParam(USE_CHIME_ANDROID_SDK, "always_register", false);

    public static final IntCachedFeatureParam sWebApkMinShellApkVersionValue =
            newIntCachedFeatureParam(WEB_APK_MIN_SHELL_APK_VERSION, "version", 146);

    public static final BooleanCachedFeatureParam sTouchToSearchCalloutIph =
            newBooleanCachedFeatureParam(TOUCH_TO_SEARCH_CALLOUT, "iph", false);

    public static final BooleanCachedFeatureParam sTouchToSearchCalloutSnippetAsSubtitle =
            newBooleanCachedFeatureParam(TOUCH_TO_SEARCH_CALLOUT, "snippet_as_subtitle", false);

    public static final IntCachedFeatureParam sAndroidTipsNotificationsV2CooldownDays =
            newIntCachedFeatureParam(
                    ANDROID_TIPS_NOTIFICATIONS_V2, "tips_opt_in_promo_cooldown_days", 7);

    public static final IntCachedFeatureParam sAndroidTipsNotificationsV2MaxShowCount =
            newIntCachedFeatureParam(
                    ANDROID_TIPS_NOTIFICATIONS_V2, "max_tips_opt_in_promo_show_count", 2);

    public static final BooleanCachedFeatureParam sTipsSelfServiceAlwaysShowOptInPromo =
            newBooleanCachedFeatureParam(TIPS_SELF_SERVICE, "always_show_opt_in_promo", false);

    public static final BooleanCachedFeatureParam sTipsSelfServiceResetFeatureTipShown =
            newBooleanCachedFeatureParam(TIPS_SELF_SERVICE, "reset_feature_tip_shown", false);

    public static final BooleanCachedFeatureParam sWebAppShortEdgesCutoutModeStandalone =
            newBooleanCachedFeatureParam(
                    WEB_APP_SHORT_EDGES_CUTOUT_MODE, "enable_standalone", false);

    public static final BooleanCachedFeatureParam sWebAppShortEdgesCutoutModeTwa =
            newBooleanCachedFeatureParam(WEB_APP_SHORT_EDGES_CUTOUT_MODE, "enable_twa", false);

    /** All {@link CachedFeatureParam}s of features in this FeatureList */
    public static final List<CachedFeatureParam<?>> sParamsCached =
            List.of(
                    // keep-sorted start
                    sAndroidAnimatedProgressBarFpsCap,
                    sAndroidApbJumpToCompletionNoFade,
                    sAndroidApbJumpToCompletionWithFade,
                    sAndroidAppIntegrationModuleShowThirdPartyCard,
                    sAndroidAppIntegrationMultiDataSourceSkipDeviceCheck,
                    sAndroidAppIntegrationMultiDataSourceSkipSchemaCheck,
                    sAndroidAppRatingPromptBypassChecks,
                    sAndroidBottomBarAlwaysUseFilledGlicIcon,
                    sAndroidBottomBarDefaultUserEnabled,
                    sAndroidBottomBarEducationAddressBarIphEnabled,
                    sAndroidBottomBarEducationEnabled,
                    sAndroidBottomBarEducationGeminiFocused,
                    sAndroidBottomBarHeightDp,
                    sAndroidBottomBarKeepAppMenuInToolbar,
                    sAndroidBottomBarLongPressMenuEnabled,
                    sAndroidBottomBarMoveToolbarSettingsToAppearance,
                    sAndroidBottomBarNtpScrollOffEnabled,
                    sAndroidBottomBarPinDefaultUserEnabled,
                    sAndroidBottomBarRemoveTopPaddingForBottomOmnibox,
                    sAndroidBottomBarShowBottomBarOnGts,
                    sAndroidBottomBarShowGlicSettingToggle,
                    sAndroidBottomBarShowSettingsToggle,
                    sAndroidBottomBarShowUpdateBadge,
                    sAndroidBottomBarUsePinnedDefaultUserEnabled,
                    sAndroidTipsNotificationsV2CooldownDays,
                    sAndroidTipsNotificationsV2MaxShowCount,
                    sAndroidVerticalTabsBlockDrawOnColdStart,
                    sAndroidVerticalTabsEnableByDefault,
                    sAndroidVerticalTabsMultiTabDrag,
                    sBackgroundThreadPoolFieldTrialConfig,
                    sBrowserControlsLockoutFullscreenLoadDelayMs,
                    sBrowserControlsLockoutMinimumShowDurationMs,
                    sCctAutoTranslateAllowAllFirstParties,
                    sCctAutoTranslatePackageNamesAllowlist,
                    sCctGoogleBottomBarButtonList,
                    sCctGoogleBottomBarNoVariantHeightDp,
                    sCctGoogleBottomBarVariantLayoutsGoogleDseCheckEnabled,
                    sCctGoogleBottomBarVariantLayoutsSingleDeckerHeightDp,
                    sCctGoogleBottomBarVariantLayoutsVariantLayout,
                    sCctMinimizedEnabledByDefaultManufacturerExcludeList,
                    sCctResetMinimumTimeoutMinutesAllowed,
                    sCctResetTimeoutMinutesOverride,
                    sCctResizableForThirdPartiesAllowlistEntries,
                    sCctResizableForThirdPartiesDefaultPolicy,
                    sCctResizableForThirdPartiesDenylistEntries,
                    sClampAutomotiveScalingMaxScalingPercentage,
                    sClankOmniboxMinimizationArm,
                    sClankOmniboxMinimizationFallbackShowAfterMs,
                    sClankOmniboxMinimizationMiniToolbarHeightDp,
                    sClankOmniboxMinimizationSuppressPullToRefreshReveal,
                    sClankStartupLatencyInjectionAmountMs,
                    sDefaultBrowserPromoEntryPointShowAppMenu,
                    sDisablePartnerHomepageAndroidApplyToAllCountries,
                    sDisablePartnerHomepageAndroidForZeroTabs,
                    sEdgeToEdgeTabletInvisibleBottomChinMinWidth,
                    sEdgeToEdgeTabletMinWidthThreshold,
                    sEdgeToEdgeTopInsetEnableTopEdgeToEdge,
                    sEdgeToEdgeUseBackupNavbarInsetsOemList,
                    sEdgeToEdgeUseBackupNavbarInsetsOemMinVersions,
                    sEdgeToEdgeUseBackupNavbarInsetsUseGestures,
                    sEnableAndroidSidePanelDisableAnimations,
                    sGestureUserEducationPageDelay,
                    sGlicBackgroundActuationRequireNotifications,
                    sGlicShowTaskInProgressSnackbar,
                    sHomeButtonRemovalApplyToAllCountries,
                    sHomeButtonRemovalEverywhere,
                    sHomeButtonRemovalKeepOnNtp,
                    sHomeButtonRemovalSetDefaultToFalseOnHomepageOnDesktop,
                    sInAppUpdateRestartMode,
                    sLockTopControlsForceAdjustHeightOnStartup,
                    sLowMemoryDeviceThresholdMb,
                    sMaliciousApkDownloadCheckTelemetryOnly,
                    sMostVisitedTilesReselectLaxPath,
                    sMostVisitedTilesReselectLaxQuery,
                    sMostVisitedTilesReselectLaxRef,
                    sMostVisitedTilesReselectLaxSchemeHost,
                    sNewTabPageCustomizationThemeDebugDailyRefreshThresholdMs,
                    sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet,
                    sNewTabPageCustomizationThemeDebugShowColorPicker,
                    sNotificationTrampolineImmediateJobDurationMs,
                    sNotificationTrampolineLongJobDurationMs,
                    sNotificationTrampolineNormalJobDurationMs,
                    sNotificationTrampolineTimeoutPriorNativeInitMs,
                    sOmahaMinSdkVersionMinSdkVersion,
                    sPriceChangeModuleSkipShoppingPersistedTabDataDelayedInit,
                    sReadAloudAudioOverviewsSpeedAdditionPercentage,
                    sReadAloudAudioOverviewsSupportedLanguages,
                    sSafetyFrePromoArm,
                    sSettingsIaReorganizationArm,
                    sShouldConsiderLanguageInOverviewReadability,
                    sStartSurfaceReturnTimeTabletSecs,
                    sTabStorageSqlitePrototypePhase,
                    sTabWindowManagerReportIndicesMismatchTimeDiffThresholdMs,
                    sTabbedCctEnableSearchBar,
                    sTabbedCctShowExpiryBanner,
                    sTipsSelfServiceAlwaysShowOptInPromo,
                    sTipsSelfServiceResetFeatureTipShown,
                    sTouchToSearchCalloutIph,
                    sTouchToSearchCalloutSnippetAsSubtitle,
                    sUseChimeAndroidSdkAlwaysRegister,
                    sWebApkMinShellApkVersionValue,
                    sWebAppShortEdgesCutoutModeStandalone,
                    sWebAppShortEdgesCutoutModeTwa
                    // keep-sorted end
                    );

    // Mutable*ParamWithSafeDefault instances.
    /* Alphabetical: */

    public static final MutableBooleanParamWithSafeDefault
            sAndroidTabDeclutterArchiveOnDesktopDisableByDefault =
                    sAndroidTabDeclutterArchiveOnDesktop.newBooleanParam(
                            "disable_by_default", false);
    public static final MutableBooleanParamWithSafeDefault
            sAndroidTabDeclutterArchiveOnDesktopForceDisable =
                    sAndroidTabDeclutterArchiveOnDesktop.newBooleanParam("force_disable", false);
    public static final MutableIntParamWithSafeDefault
            sAutofillCardScanningBugfixesAvailabilityTimeoutMs =
                    sAutofillCardScanningBugfixes.newIntParam("availability_timeout_ms", 200);
    public static final MutableBooleanParamWithSafeDefault sContextualTasksEntryPointsAppMenu =
            sContextualTasksEntryPoints.newBooleanParam("app_menu", true);
    public static final MutableBooleanParamWithSafeDefault
            sContextualTasksEntryPointsForceToolbarButton =
                    sContextualTasksEntryPoints.newBooleanParam("force_toolbar_button", false);
    public static final MutableBooleanParamWithSafeDefault
            sContextualTasksEntryPointsImageContextMenu =
                    sContextualTasksEntryPoints.newBooleanParam("image_context_menu", true);
    public static final MutableBooleanParamWithSafeDefault sContextualTasksEntryPointsOmnibox =
            sContextualTasksEntryPoints.newBooleanParam("omnibox", true);
    public static final MutableBooleanParamWithSafeDefault
            sContextualTasksEntryPointsPageContextMenu =
                    sContextualTasksEntryPoints.newBooleanParam("page_context_menu", true);
    public static final MutableBooleanParamWithSafeDefault
            sContextualTasksEntryPointsToolbarButton =
                    sContextualTasksEntryPoints.newBooleanParam("toolbar_button", true);
    public static final MutableBooleanParamWithSafeDefault
            sCriticalActionHistoryEnableChatLinkouts =
                    sCriticalActionHistory.newBooleanParam("enable_chat_linkouts", true);
    public static final MutableBooleanParamWithSafeDefault
            sCrossWindowTabGroupOperationsRemoteGroupOperations =
                    sCrossWindowTabGroupOperations.newBooleanParam(
                            "remote_group_operations", false);
    public static final MutableBooleanParamWithSafeDefault sFREStringChangesPersonalized =
            sFREStringChanges.newBooleanParam(FRE_STRING_CHANGES_PERSONALIZED, false);
    public static final MutableBooleanParamWithSafeDefault sFREStringChangesSafety =
            sFREStringChanges.newBooleanParam(FRE_STRING_CHANGES_SAFETY, false);
    public static final MutableBooleanParamWithSafeDefault sFREStringChangesSeamlessness =
            sFREStringChanges.newBooleanParam(FRE_STRING_CHANGES_SEAMLESSNESS, false);
    public static final MutableBooleanParamWithSafeDefault sInlinePdfV2EnableFormFilling =
            sInlinePdfV2.newBooleanParam("enable_form_filling", false);
    public static final MutableIntParamWithSafeDefault sLongScreenshotsNumViewportsCriticalMemory =
            sLongScreenshotsNumViewports.newIntParam("num_viewports_critical_memory", 5);
    public static final MutableIntParamWithSafeDefault sLongScreenshotsNumViewportsModerateMemory =
            sLongScreenshotsNumViewports.newIntParam("num_viewports_moderate_memory", 7);
    public static final MutableBooleanParamWithSafeDefault
            sOnDemandBackgroundTabContextCaptureCancelLoadOnDeselection =
                    sOnDemandBackgroundTabContextCaptureOptimization.newBooleanParam(
                            "cancel_load_on_deselection", false);
    public static final MutableBooleanParamWithSafeDefault
            sOnDemandBackgroundTabContextCaptureLimitConcurrentLoadIfNeeded =
                    sOnDemandBackgroundTabContextCaptureOptimization.newBooleanParam(
                            "limit_concurrent_load_if_needed", false);
    public static final MutableIntParamWithSafeDefault
            sOnDemandBackgroundTabContextCaptureMaximumConcurrentLoadIfNeeded =
                    sOnDemandBackgroundTabContextCaptureOptimization.newIntParam(
                            "maximum_concurrent_load_if_needed", 4);
    public static final MutableIntParamWithSafeDefault
            sOnDemandBackgroundTabContextCaptureMinimumConcurrentLoadIfNeeded =
                    sOnDemandBackgroundTabContextCaptureOptimization.newIntParam(
                            "minimum_concurrent_load_if_needed", 1);
    public static final MutableBooleanParamWithSafeDefault sOnDemandBackgroundTabEnableFirstPaint =
            sOnDemandBackgroundTabContextCaptureOptimization.newBooleanParam(
                    "enable_first_paint", false);
    public static final MutableIntParamWithSafeDefault sOnDemandBackgroundTabFirstPaintDelayMs =
            sOnDemandBackgroundTabContextCaptureOptimization.newIntParam("first_paint_delay_ms", 0);
    public static final MutableBooleanParamWithSafeDefault
            sOnDemandBackgroundTabReleaseSlotOnDomContentLoaded =
                    sOnDemandBackgroundTabContextCaptureOptimization.newBooleanParam(
                            "release_slot_on_dom_content_loaded", false);
    public static final MutableBooleanParamWithSafeDefault sSwipeToSwitchPaneAnimateSearchBox =
            sEnableSwipeToSwitchPane.newBooleanParam("animate_search_box", false);
    public static final MutableBooleanParamWithSafeDefault
            sTabBottomSheetSuppressBottomToolbarWhileOpen =
                    sTabBottomSheet.newBooleanParam("suppress_bottom_toolbar_while_open", false);
    public static final MutableBooleanParamWithSafeDefault sTabUiDataVirtualizationFlat =
            sTabUiDataVirtualization.newBooleanParam("enable_flat", true);
    public static final MutableBooleanParamWithSafeDefault sTabUiDataVirtualizationGrouped =
            sTabUiDataVirtualization.newBooleanParam("enable_grouped", true);
    public static final MutableBooleanParamWithSafeDefault sTabUiDataVirtualizationNested =
            sTabUiDataVirtualization.newBooleanParam("enable_nested", true);
    public static final MutableBooleanParamWithSafeDefault sXplatSyncedSetupThemesObservationOnly =
            sXplatSyncedSetupThemes.newBooleanParam(
                    XPLAT_SYNCED_SETUP_THEMES_OBSERVATION_ONLY, false);
}
