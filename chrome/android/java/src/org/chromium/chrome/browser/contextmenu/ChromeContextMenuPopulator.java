// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextmenu;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.contextmenu.ContextMenuItemWithIconButtonProperties.END_BUTTON_CONTENT_DESC;
import static org.chromium.chrome.browser.contextmenu.ContextMenuItemWithIconButtonProperties.END_BUTTON_IMAGE;
import static org.chromium.chrome.browser.contextmenu.ContextMenuItemWithIconButtonProperties.END_BUTTON_MENU_ID;
import static org.chromium.chrome.browser.incognito.IncognitoUtils.shouldOpenIncognitoAsWindow;
import static org.chromium.ui.listmenu.ListMenuItemProperties.ENABLED;
import static org.chromium.ui.listmenu.ListMenuItemProperties.MENU_ITEM_ID;
import static org.chromium.ui.listmenu.ListMenuItemProperties.SHORTCUT_TEXT;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TEXT_APPEARANCE_ID;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TITLE;

import android.app.Activity;
import android.app.ActivityOptions;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.graphics.drawable.Drawable;
import android.net.MailTo;
import android.net.Uri;
import android.text.TextUtils;
import android.util.Pair;
import android.util.SparseArray;
import android.webkit.URLUtil;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomContentAction;
import androidx.browser.customtabs.CustomTabsIntent;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.LocaleUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.KeyboardShortcuts;
import org.chromium.chrome.browser.bookmarks.BookmarkUtils;
import org.chromium.chrome.browser.contextmenu.ChromeContextMenuItem.Item;
import org.chromium.chrome.browser.contextmenu.ContextMenuCoordinator.ContextMenuItemType;
import org.chromium.chrome.browser.contextual_tasks.ContextualTasksUtils;
import org.chromium.chrome.browser.devtools.DevToolsWindowAndroid;
import org.chromium.chrome.browser.download.DownloadUtils;
import org.chromium.chrome.browser.enterprise.util.DataProtectionBridge;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicContextMenuUtils;
import org.chromium.chrome.browser.glic.GlicContextMenuUtils.LinkMenuPosition;
import org.chromium.chrome.browser.glic.GlicKeyedService.GlicInvocationSource;
import org.chromium.chrome.browser.glic.GlicKeyedServiceHandler;
import org.chromium.chrome.browser.glic.GlicMetrics;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.lens.LensController;
import org.chromium.chrome.browser.lens.LensEntryPoint;
import org.chromium.chrome.browser.lens.LensIdentityUtils;
import org.chromium.chrome.browser.lens.LensIntentParams;
import org.chromium.chrome.browser.lens.LensMetrics;
import org.chromium.chrome.browser.lens.LensSupportStatusHelper;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.share.ChromeShareExtras;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin;
import org.chromium.chrome.browser.share.ShareHelper;
import org.chromium.chrome.browser.share.ShareUtils;
import org.chromium.chrome.browser.share.link_to_text.LinkToTextBridge;
import org.chromium.chrome.browser.share.link_to_text.LinkToTextHelper;
import org.chromium.chrome.browser.share.qrcode.QrCodeCoordinator;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabContextMenuItemDelegate;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.chrome.browser.translate.TranslateUtils;
import org.chromium.chrome.browser.ui.lens.LensOverlayCoordinator;
import org.chromium.chrome.browser.ui.lens.LensOverlayInvocationSource;
import org.chromium.chrome.browser.ui.lens.LensOverlayTabHelper;
import org.chromium.chrome.browser.ui.signin.ForcedSigninStatusProvider;
import org.chromium.components.browser_ui.share.ShareParams;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.embedder_support.contextmenu.ChipDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuImageFormat;
import org.chromium.components.embedder_support.contextmenu.ContextMenuItemDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuNativeDelegate;
import org.chromium.components.embedder_support.contextmenu.ContextMenuParams;
import org.chromium.components.embedder_support.contextmenu.ContextMenuPopulator;
import org.chromium.components.embedder_support.contextmenu.ContextMenuUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.content_public.browser.BrowserStartupController;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuSubmenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.mojom.MenuSourceType;
import org.chromium.ui.widget.Toast;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.function.Supplier;

/** A {@link ContextMenuPopulator} used for showing the default Chrome context menu. */
@NullMarked
public class ChromeContextMenuPopulator implements ContextMenuPopulator {
    private static final int CUSTOM_MENU_ITEM_ID_START =
            1512; // Random id to avoid possible collisions.
    private static final int MAX_CUSTOM_MENU_ITEMS = 4;
    private static final String TAG = "CCMenuPopulator";
    private static final String LENS_SUPPORT_STATUS_HISTOGRAM_NAME =
            "ContextMenu.LensSupportStatus";
    private static final String UMA_CONTEXTUAL_CUSTOM_ACTION_TYPE_DISPLAYED =
            "CustomTabs.ContextMenu.DisplayedContextualCustomActionType";
    private static final String UMA_CONTEXTUAL_CUSTOM_ACTION_TYPE_SELECTED =
            "CustomTabs.ContextMenu.SelectedContextualCustomActionType";
    private static @Nullable Boolean sIsDefaultBrowserForTesting;

    private final Context mContext;
    private final ContextMenuItemDelegate mItemDelegate;
    private final List<CustomContentAction> mCustomContentActions;
    private final @ContextMenuMode int mMode;
    private final Supplier<@Nullable ShareDelegate> mShareDelegateSupplier;
    private final ContextMenuParams mParams;
    private final ContextMenuNativeDelegate mNativeDelegate;

    private final boolean mIsDownloadRestrictedByPolicy;
    private final SparseArray<CustomContentAction> mCustomActionMap;

    /** Glic invocation sources of the Glic items shown in this menu. */
    private final Set<Integer> mShownGlicSources = new HashSet<>();

    /** Glic invocation source of the Glic item the user clicked, or null if none. */
    private @Nullable Integer mClickedGlicSource;

    private PendingIntentSender mPendingIntentSender;

    /** Defines the context menu modes */
    @IntDef({
        ContextMenuMode.NORMAL,
        ContextMenuMode.CUSTOM_TAB,
        ContextMenuMode.WEB_APP,
        ContextMenuMode.NETWORK_BOUND_TAB,
        ContextMenuMode.THIN_WEB_VIEW
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ContextMenuMode {
        int NORMAL = 0; /* Default mode*/
        int CUSTOM_TAB = 1; /* Custom tab mode */
        int WEB_APP = 2; /* Full screen mode */

        /**
         * Network bound tab mode, designed for multi-network Custom Tab (CCT), see {@link
         * org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider#
         * hasTargetNetwork()}, corresponding to {@link
         * org.chromium.chrome.browser.customtabs.CustomTabsUiType#NETWORK_BOUND_TAB}. This mode
         * inherits the context menu of CUSTOM_TAB mode with the exception of "Open in new Chrome
         * tab" and "Open in Incognito tab" items, which are omitted.
         */
        int NETWORK_BOUND_TAB = 3;

        /**
         * Thin Web View mode, designed for Thin Web View, see {@link
         * org.chromium.components.thin_webview.ThinWebView}. This mode inherits the context menu of
         * WEB_APP with the exception of "Open in new Chrome tab" item and "Read later", which are
         * omitted.
         */
        int THIN_WEB_VIEW = 4;
    }

    // LINT.IfChange(ContextualCustomActionType)
    @IntDef({
        ContextualCustomActionType.LINK,
        ContextualCustomActionType.IMAGE,
        ContextualCustomActionType.COUNT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface ContextualCustomActionType {
        int LINK = 0;
        int IMAGE = 1;
        int COUNT = 2;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/custom_tabs/enums.xml:ContextualCustomActionType)

    static class ContextMenuUma {
        // Note: these values must match the ContextMenuOptionAndroid enum in
        // tools/metrics/histograms/metadata/android/enums.xml.
        // Only add values to the end, right before NUM_ENTRIES!
        // LINT.IfChange(ContextMenuUma.Action)
        @IntDef({
            Action.OPEN_IN_NEW_TAB,
            Action.OPEN_IN_INCOGNITO_TAB,
            Action.COPY_LINK_ADDRESS,
            Action.COPY_EMAIL_ADDRESS,
            Action.COPY_LINK_TEXT,
            Action.SAVE_LINK,
            Action.SAVE_IMAGE,
            Action.OPEN_IMAGE,
            Action.OPEN_IMAGE_IN_NEW_TAB,
            Action.SEARCH_BY_IMAGE,
            Action.SAVE_VIDEO,
            Action.SHARE_IMAGE,
            Action.OPEN_IN_OTHER_WINDOW,
            Action.OPEN_IN_NEW_WINDOW,
            Action.SEND_EMAIL,
            Action.ADD_TO_CONTACTS,
            Action.CALL,
            Action.SEND_TEXT_MESSAGE,
            Action.COPY_PHONE_NUMBER,
            Action.OPEN_IN_NEW_CHROME_TAB,
            Action.OPEN_IN_CHROME_INCOGNITO_TAB,
            Action.OPEN_IN_BROWSER,
            Action.OPEN_IN_CHROME,
            Action.SHARE_LINK,
            Action.OPEN_IN_EPHEMERAL_TAB,
            Action.OPEN_IMAGE_IN_EPHEMERAL_TAB,
            Action.DIRECT_SHARE_LINK,
            Action.DIRECT_SHARE_IMAGE,
            Action.SEARCH_WITH_GOOGLE_LENS,
            Action.COPY_IMAGE,
            Action.READ_LATER,
            Action.SHOP_WITH_GOOGLE_LENS_CHIP,
            Action.TRANSLATE_WITH_GOOGLE_LENS_CHIP,
            Action.SHARE_HIGHLIGHT,
            Action.REMOVE_HIGHLIGHT,
            Action.LEARN_MORE,
            Action.OPEN_IN_NEW_TAB_IN_GROUP,
            Action.SAVE_PAGE,
            Action.SHARE_PAGE,
            Action.PRINT_PAGE,
            Action.BACK,
            Action.FORWARD,
            Action.RELOAD,
            Action.INSPECT_ELEMENT,
            Action.SHOW_INTEREST_IN_ELEMENT,
            Action.ENTER_PICTURE_IN_PICTURE,
            Action.EXIT_PICTURE_IN_PICTURE,
            Action.OPEN_IN_INCOGNITO_WINDOW,
            Action.VIEW_PAGE_SOURCE,
            Action.COPY_VIDEO_FRAME,
            Action.DOWNLOAD_VIDEO_FRAME,
            Action.READING_MODE,
            Action.SEND_TAB_TO_SELF,
            Action.TRANSLATE,
            Action.CREATE_QR_CODE,
            Action.ASK_GEMINI,
            Action.ASK_GEMINI_IMAGE,
            Action.ASK_GOOGLE_ABOUT_PAGE,
            Action.ASK_GOOGLE_ABOUT_IMAGE,
            Action.SEARCH_TAB_WITH_GOOGLE_LENS,
            Action.OPEN_IN_SPLIT_VIEW,
        })
        @Retention(RetentionPolicy.SOURCE)
        public @interface Action {
            int OPEN_IN_NEW_TAB = 0;
            int OPEN_IN_INCOGNITO_TAB = 1;
            int COPY_LINK_ADDRESS = 2;
            int COPY_EMAIL_ADDRESS = 3;
            int COPY_LINK_TEXT = 4;
            int SAVE_LINK = 5;
            int SAVE_IMAGE = 6;
            int OPEN_IMAGE = 7;
            int OPEN_IMAGE_IN_NEW_TAB = 8;
            int SEARCH_BY_IMAGE = 9;
            // int LOAD_ORIGINAL_IMAGE = 10;  // Deprecated.
            int SAVE_VIDEO = 11;
            int SHARE_IMAGE = 12;
            int OPEN_IN_OTHER_WINDOW = 13;
            int SEND_EMAIL = 14;
            int ADD_TO_CONTACTS = 15;
            int CALL = 16;
            int SEND_TEXT_MESSAGE = 17;
            int COPY_PHONE_NUMBER = 18;
            int OPEN_IN_NEW_CHROME_TAB = 19;
            int OPEN_IN_CHROME_INCOGNITO_TAB = 20;
            int OPEN_IN_BROWSER = 21;
            int OPEN_IN_CHROME = 22;
            int SHARE_LINK = 23;
            int OPEN_IN_EPHEMERAL_TAB = 24;
            int OPEN_IMAGE_IN_EPHEMERAL_TAB = 25;
            int DIRECT_SHARE_LINK = 26;
            int DIRECT_SHARE_IMAGE = 27;
            int SEARCH_WITH_GOOGLE_LENS = 28;
            int COPY_IMAGE = 29;
            // int SHOP_SIMILAR_PRODUCTS = 30;  Deprecated since 06/2021.
            // int SHOP_IMAGE_WITH_GOOGLE_LENS = 31;  // Deprecated.
            // int SEARCH_SIMILAR_PRODUCTS = 32;  // Deprecated since 06/2021.
            int READ_LATER = 33;
            int SHOP_WITH_GOOGLE_LENS_CHIP = 34;
            int TRANSLATE_WITH_GOOGLE_LENS_CHIP = 35;
            int SHARE_HIGHLIGHT = 36;
            int REMOVE_HIGHLIGHT = 37;
            int LEARN_MORE = 38;
            int OPEN_IN_NEW_TAB_IN_GROUP = 39;
            int OPEN_IN_NEW_WINDOW = 40;
            int SAVE_PAGE = 41;
            int SHARE_PAGE = 42;
            int PRINT_PAGE = 43;
            int BACK = 44;
            int FORWARD = 45;
            int RELOAD = 46;
            int INSPECT_ELEMENT = 47;
            int SHOW_INTEREST_IN_ELEMENT = 48;
            int ENTER_PICTURE_IN_PICTURE = 49;
            int EXIT_PICTURE_IN_PICTURE = 50;
            int OPEN_IN_INCOGNITO_WINDOW = 51;
            int VIEW_PAGE_SOURCE = 52;
            int COPY_VIDEO_FRAME = 53;
            int DOWNLOAD_VIDEO_FRAME = 54;
            int READING_MODE = 55;
            int SEND_TAB_TO_SELF = 56;
            int TRANSLATE = 57;
            int CREATE_QR_CODE = 58;
            int ASK_GEMINI = 59;
            int ASK_GEMINI_IMAGE = 60;
            int ASK_GOOGLE_ABOUT_PAGE = 61;
            int ASK_GOOGLE_ABOUT_IMAGE = 62;
            int SEARCH_TAB_WITH_GOOGLE_LENS = 63;
            int OPEN_IN_SPLIT_VIEW = 64;
            int NUM_ENTRIES = 65;
        }

        // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:ContextMenuOptionAndroid)

        /**
         * Records a histogram entry when the user selects an item from a context menu.
         *
         * @param params The ContextMenuParams describing the current context menu.
         * @param action The action that the user selected (e.g. ACTION_SAVE_IMAGE).
         */
        static void record(ContextMenuParams params, @Action int action) {
            String histogramName =
                    String.format(
                            "ContextMenu.SelectedOptionAndroid.%s",
                            ContextMenuUtils.getContextMenuTypeForHistogram(params));

            // Record SharedHighlightingInteraction only for Shared Highlighting V2 menu options
            // (share highlight, remove highlight and learn more).
            if (params.getOpenedFromHighlight()
                    && !params.isVideo()
                    && !params.isImage()
                    && !params.isCanvas()) {
                assert histogramName.equals(
                        "ContextMenu.SelectedOptionAndroid.SharedHighlightingInteraction");
                if (action != Action.SHARE_HIGHLIGHT
                        && action != Action.REMOVE_HIGHLIGHT
                        && action != Action.LEARN_MORE) {
                    histogramName = "ContextMenu.SelectedOptionAndroid.Link";
                }
            }

            RecordHistogram.recordEnumeratedHistogram(histogramName, action, Action.NUM_ENTRIES);

            if (params.isAnchor() && !params.isVideo() && !params.getOpenedFromHighlight()) {
                if (params.isImage() || params.isCanvas()) {
                    assert histogramName.equals("ContextMenu.SelectedOptionAndroid.ImageLink");
                } else {
                    assert histogramName.equals("ContextMenu.SelectedOptionAndroid.Link");
                }
            }
        }

        /**
         * Records a histogram entry with a manual histogram name.
         *
         * @param histogramName The histogram name.
         * @param action The action that the user selected (e.g. ACTION_SAVE_IMAGE).
         */
        static void recordWithManualName(String histogramName, @Action int action) {
            RecordHistogram.recordEnumeratedHistogram(histogramName, action, Action.NUM_ENTRIES);
        }
    }

    /** A wrapper class for PendingIntent.send() to allow for easier mocking in tests. */
    @VisibleForTesting
    static class PendingIntentSender {
        public void send(PendingIntent pendingIntent, Context context, int code, Intent intent)
                throws PendingIntent.CanceledException {
            ActivityOptions options = ActivityOptions.makeBasic();
            ApiCompatibilityUtils.setActivityOptionsBackgroundActivityStartAllowAlways(options);
            pendingIntent.send(
                    context,
                    code,
                    intent,
                    /** onFinished= */
                    null,
                    /** handler= */
                    null,
                    /** requiredPermissions= */
                    null,
                    /** options= */
                    options.toBundle());
        }
    }

    /**
     * Builds a {@link ChromeContextMenuPopulator}.
     *
     * @param itemDelegate The {@link TabContextMenuItemDelegate} that will be notified with actions
     *     to perform when menu items are selected.
     * @param shareDelegate The Supplier of {@link ShareDelegate} that will be notified when a share
     *     action is performed.
     * @param customContentActions List of {link CustomContentAction} defined by the developer to
     *     show in CCTs.
     * @param mode Defines the context menu mode
     * @param externalAuthUtils {@link ExternalAuthUtils} instance.
     * @param context The {@link Context} used to retrieve the strings.
     * @param params The {@link ContextMenuParams} to populate the menu items.
     * @param nativeDelegate The {@link ContextMenuNativeDelegate} used to interact with native.
     */
    public ChromeContextMenuPopulator(
            ContextMenuItemDelegate itemDelegate,
            Supplier<@Nullable ShareDelegate> shareDelegate,
            List<CustomContentAction> customContentActions,
            @ContextMenuMode int mode,
            Context context,
            ContextMenuParams params,
            ContextMenuNativeDelegate nativeDelegate) {
        mItemDelegate = itemDelegate;
        mShareDelegateSupplier = shareDelegate;
        mMode = mode;
        mContext = context;
        mParams = params;
        mNativeDelegate = nativeDelegate;
        mIsDownloadRestrictedByPolicy = DownloadUtils.isDownloadRestrictedByPolicy(getProfile());
        mCustomActionMap = new SparseArray<>();
        mPendingIntentSender = new PendingIntentSender();
        if (customContentActions.size() > MAX_CUSTOM_MENU_ITEMS) {
            customContentActions = customContentActions.subList(0, MAX_CUSTOM_MENU_ITEMS);
        }
        mCustomContentActions = customContentActions;
    }

    /**
     * Gets the link of the item or empty text if the Url is empty.
     *
     * @return A string with the link or an empty string.
     */
    public static String createUrlText(GURL url) {
        if (!isEmptyUrl(url)) {
            return getUrlText(url);
        }
        return "";
    }

    private static String getUrlText(GURL url) {
        // ContextMenuParams can only be created after the browser has started.
        assert BrowserStartupController.getInstance().isFullBrowserStarted();
        return UrlFormatter.formatUrlForDisplayOmitSchemeOmitTrivialSubdomains(url.getSpec());
    }

    private boolean areMandatoryFlowsCompleted(Profile profile) {
        return FirstRunStatus.getFirstRunFlowComplete()
                && !ForcedSigninStatusProvider.getForProfile(profile).isForcedSigninShowing();
    }

    @VisibleForTesting
    boolean shouldShowEmptySpaceContextMenu() {
        // Enable empty space context menu from mouse-right click on all device form factors, and
        // from keyboard when keyboard context menu support is enabled.
        // Limit long press (touch) as trigger only when desktop agent is used, because
        //   * some phones always identify as having a touchpad (crbug.com/429262357), and
        //   * known web compatibility issue on tablet devices (crbug.com/45188879).
        return (mParams.getSourceType() == MenuSourceType.MOUSE
                || (mParams.getSourceType() == MenuSourceType.KEYBOARD
                        && ContentFeatureMap.isEnabled(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU))
                || (mParams.getSourceType() == MenuSourceType.LONG_PRESS
                        && TabUtils.isUsingDesktopUserAgent(mItemDelegate.getWebContents())));
    }

    @VisibleForTesting
    boolean shouldShowCanvasContextMenu() {
        return mParams.getSourceType() == MenuSourceType.MOUSE
                || (mParams.getSourceType() == MenuSourceType.KEYBOARD
                        && ContentFeatureMap.isEnabled(
                                BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU));
    }

    @VisibleForTesting
    boolean shouldEnableTranslateItem() {
        Tab tab = getTab();
        if (tab == null || !TranslateUtils.canTranslateCurrentTab(tab)) {
            return false;
        }
        String pageLanguage = TranslateBridge.getCurrentLanguage(tab);
        if (TextUtils.isEmpty(pageLanguage)) return false;
        String targetLanguage = TranslateBridge.getTargetLanguageForChromium(getProfile());
        if (TextUtils.isEmpty(targetLanguage)) return false;
        return !LocaleUtils.isBaseLanguageEqual(pageLanguage, targetLanguage);
    }

    @VisibleForTesting
    boolean shouldShowDeveloperMenu() {
        return DevToolsWindowAndroid.isDevToolsAllowedFor(
                mContext, getProfile(), mItemDelegate.getWebContents());
    }

    @VisibleForTesting
    boolean shouldShowViewPageSourceMenu() {
        return DevToolsWindowAndroid.canViewSource(
                mContext, getProfile(), mItemDelegate.getWebContents());
    }

    @VisibleForTesting
    boolean shouldShowAskGeminiForLink() {
        return mMode == ContextMenuMode.NORMAL
                && UrlUtilities.isHttpOrHttps(mParams.getLinkUrl())
                && GlicContextMenuUtils.shouldShowAskGeminiForLink(getProfile(), mContext);
    }

    @VisibleForTesting
    boolean shouldShowAskGeminiForPage() {
        return mMode == ContextMenuMode.NORMAL
                && GlicContextMenuUtils.shouldShowAskGeminiForPage(getProfile(), mContext);
    }

    @VisibleForTesting
    boolean shouldShowAskGeminiForImage() {
        return mMode == ContextMenuMode.NORMAL
                && GlicContextMenuUtils.shouldShowAskGeminiForImage(getProfile());
    }

    /** Returns the Glic invocation source of the "Ask Gemini" item for this menu's target. */
    private @GlicInvocationSource int getAskGeminiInvocationSource() {
        return mParams.isAnchor()
                ? GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_LINK
                : GlicInvocationSource.WEB_CONTENTS_CONTEXT_MENU_PAGE;
    }

    private void addAskGeminiToLinkGroup(
            ModelList linkGroup, int defaultIndex, int afterCopyIndex) {
        ListItem item = createListItem(Item.ASK_GEMINI);
        switch (GlicContextMenuUtils.getAskGeminiLinkMenuPosition()) {
            case LinkMenuPosition.AFTER_COPY:
                linkGroup.add(afterCopyIndex, item);
                break;
            case LinkMenuPosition.BOTTOM:
                linkGroup.add(item);
                break;
            case LinkMenuPosition.DEFAULT:
            default:
                linkGroup.add(defaultIndex, item);
                break;
        }
        mShownGlicSources.add(getAskGeminiInvocationSource());
    }

    private static void recordGlicEntryPointClick(
            Profile profile, @GlicInvocationSource int source, Tab tab) {
        GURL url = tab.getUrl();
        boolean isNtp = url != null && UrlUtilities.isNtpUrl(url);
        GlicMetrics.recordEntryPointClick(profile, source, isNtp);
    }

    @Override
    public List<ModelList> buildContextMenu() {
        int nextCustomMenuItemId = CUSTOM_MENU_ITEM_ID_START;
        mCustomActionMap.clear();
        mShownGlicSources.clear();

        List<ModelList> groupedItems = new ArrayList<>();

        if (mParams.isPage() && shouldShowEmptySpaceContextMenu()) {
            ModelList pageNavigationGroup = new ModelList();
            if (mMode == ContextMenuMode.THIN_WEB_VIEW) {
                pageNavigationGroup.add(createListItem(Item.RELOAD));
                if (mItemDelegate.isPrintSupported()) {
                    pageNavigationGroup.add(createListItem(Item.PRINT_PAGE));
                }
            } else {
                if (mItemDelegate instanceof TabContextMenuItemDelegate tabDelegate) {
                    pageNavigationGroup.add(
                            createListItem(
                                    Item.BACK,
                                    /* showInProductHelp= */ false,
                                    tabDelegate.canCurrentTabGoBack()));
                    pageNavigationGroup.add(
                            createListItem(
                                    Item.FORWARD,
                                    /* showInProductHelp= */ false,
                                    tabDelegate.canCurrentTabGoForward()));
                }
                pageNavigationGroup.add(createListItem(Item.RELOAD));
            }
            groupedItems.add(pageNavigationGroup);

            if (shouldShowAskGeminiForPage()) {
                ModelList geminiGroup = new ModelList();
                geminiGroup.add(createListItem(Item.ASK_GEMINI));
                mShownGlicSources.add(getAskGeminiInvocationSource());
                groupedItems.add(geminiGroup);
            }

            if (mMode != ContextMenuMode.THIN_WEB_VIEW) {
                ModelList pageGroup = new ModelList();
                pageGroup.add(
                        createListItem(
                                Item.SAVE_PAGE,
                                /* showInProductHelp= */ false,
                                !mIsDownloadRestrictedByPolicy
                                        && UrlUtilities.isDownloadableScheme(
                                                mParams.getPageUrl())));
                pageGroup.add(
                        createListItem(
                                Item.PRINT_PAGE,
                                /* showInProductHelp= */ false,
                                mItemDelegate.isPrintSupported()));
                if (enableShareFromContextMenu()) {
                    pageGroup.add(createShareListItem(Item.SHARE_PAGE, Item.DIRECT_SHARE_LINK));
                }
                if (shouldShowLensOverlay()) {
                    Tab tab = getTab();
                    boolean isEnabled = !LensOverlayTabHelper.isOverlayShowing(tab);
                    pageGroup.add(
                            createListItem(
                                    Item.SEARCH_TAB_WITH_GOOGLE_LENS,
                                    /* showInProductHelp= */ true,
                                    isEnabled));
                    maybeRecordUkmLensShown();
                }
                if (ContextualTasksUtils.shouldShowAskGoogleEntryPoint(
                        getTab(), ChromeFeatureList.sContextualTasksEntryPointsPageContextMenu)) {
                    pageGroup.add(createListItem(Item.ASK_GOOGLE_ABOUT_PAGE));
                }
                boolean isChromeOrNativePage =
                        UrlUtilities.isChromeScheme(mParams.getPageUrl())
                                || (getTab() != null && getTab().isNativePage());
                pageGroup.add(
                        createListItem(
                                Item.READING_MODE,
                                /* showInProductHelp= */ false,
                                !isChromeOrNativePage
                                        && !WebDistillerUrlUtils.isDistilledPage(
                                                mParams.getPageUrl())));
                groupedItems.add(pageGroup);

                ModelList shareGroup = new ModelList();
                Integer sendTabToSelfDisplayReason =
                        SendTabToSelfAndroidBridge.getEntryPointDisplayReason(
                                getProfile(), mParams.getPageUrl().getSpec());
                shareGroup.add(
                        createListItem(
                                Item.SEND_TAB_TO_SELF,
                                /* showInProductHelp= */ false,
                                sendTabToSelfDisplayReason != null));
                shareGroup.add(
                        createListItem(
                                Item.CREATE_QR_CODE,
                                /* showInProductHelp= */ false,
                                !isEmptyUrl(mParams.getPageUrl())));
                groupedItems.add(shareGroup);

                ModelList utilGroup = new ModelList();
                utilGroup.add(
                        createListItem(
                                Item.TRANSLATE,
                                /* showInProductHelp= */ false,
                                shouldEnableTranslateItem()));
                groupedItems.add(utilGroup);
            }
        }
        if (mParams.isAnchor()) {
            ModelList linkGroup = new ModelList();
            boolean showAskGeminiForLink = false;
            int askGeminiDefaultIndex = 0;
            if (areMandatoryFlowsCompleted(getProfile())
                    && !isEmptyUrl(mParams.getUrl())
                    && UrlUtilities.isAcceptedScheme(mParams.getUrl())) {
                if (mMode == ContextMenuMode.NORMAL) {
                    boolean disableRegularLinkItems =
                            !mItemDelegate.isIncognito()
                                    && IncognitoUtils.isIncognitoModeForced(getProfile());
                    ListItem openInNewTabItem =
                            createManagedListItem(Item.OPEN_IN_NEW_TAB, disableRegularLinkItems);
                    ListItem openInNewTabInGroupItem =
                            createManagedListItem(
                                    Item.OPEN_IN_NEW_TAB_IN_GROUP, disableRegularLinkItems);
                    linkGroup.add(openInNewTabItem);
                    linkGroup.add(openInNewTabInGroupItem);
                    if (!mItemDelegate.isIncognito()
                            && mItemDelegate.isIncognitoSupported()
                            && !shouldOpenIncognitoAsWindow()) {
                        linkGroup.add(createListItem(Item.OPEN_IN_INCOGNITO_TAB));
                    }
                    if (MultiWindowUtils.isLinkNavigationToNewWindowSupported()) {
                        ListItem openInNewWindowItem =
                                createManagedListItem(
                                        Item.OPEN_IN_NEW_WINDOW, disableRegularLinkItems);
                        linkGroup.add(openInNewWindowItem);
                    } else if (mItemDelegate.isOpenInOtherWindowSupported()) {
                        linkGroup.add(
                                createManagedListItem(
                                        Item.OPEN_IN_OTHER_WINDOW, disableRegularLinkItems));
                    }
                    if (!mItemDelegate.isIncognito()
                            && mItemDelegate.isIncognitoSupported()
                            && MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported()) {
                        linkGroup.add(createListItem(Item.OPEN_IN_INCOGNITO_WINDOW));
                    }
                    if (mItemDelegate.supportsOpenInSplitView()) {
                        linkGroup.add(
                                createManagedListItem(
                                        Item.OPEN_IN_SPLIT_VIEW, disableRegularLinkItems));
                    }
                } else if (mMode == ContextMenuMode.THIN_WEB_VIEW) {
                    if (mItemDelegate.supportsOpenInNewTab()) {
                        linkGroup.add(createListItem(Item.OPEN_IN_NEW_TAB));
                    }
                    if (mItemDelegate.supportsOpenInNewTabInGroup()) {
                        linkGroup.add(createListItem(Item.OPEN_IN_NEW_TAB_IN_GROUP));
                    }
                    if (!mItemDelegate.isIncognito()
                            && mItemDelegate.isIncognitoSupported()
                            && !shouldOpenIncognitoAsWindow()
                            && mItemDelegate.supportsOpenInNewIncognitoTab()) {
                        linkGroup.add(createListItem(Item.OPEN_IN_INCOGNITO_TAB));
                    }
                    if (MultiWindowUtils.isLinkNavigationToNewWindowSupported()
                            && mItemDelegate.supportsOpenInNewWindow()) {
                        linkGroup.add(createListItem(Item.OPEN_IN_NEW_WINDOW));
                    }
                    if (!mItemDelegate.isIncognito()
                            && mItemDelegate.isIncognitoSupported()
                            && MultiWindowUtils.isLinkNavigationToIncognitoWindowSupported()
                            && mItemDelegate.supportsOpenInIncognitoWindow()) {
                        linkGroup.add(createListItem(Item.OPEN_IN_INCOGNITO_WINDOW));
                    }
                }
                if (mParams.getOpenedFromInterestFor()) {
                    // This is a context menu for a link with `interestfor`. Add a context menu
                    // item to show interest in the link.
                    linkGroup.add(createListItem(Item.SHOW_INTEREST_IN_ELEMENT));
                    // Additionally record `interestfor` activations in a separate category,
                    // "LinkWithInterestFor", which only records activations from links that
                    // have the `interestfor` attribute.
                    maybeRecordBooleanUkm("ContextMenuAndroid.Shown", "LinkWithInterestFor");
                }
                if ((mMode == ContextMenuMode.NORMAL
                                || mMode == ContextMenuMode.CUSTOM_TAB
                                || (mMode == ContextMenuMode.THIN_WEB_VIEW
                                        && mItemDelegate.supportsOpenInEphemeralTab()))
                        && EphemeralTabCoordinator.isSupported()) {
                    boolean isDataUrl =
                            mParams.getUrl().getScheme().equals(UrlConstants.DATA_SCHEME);
                    if (!isDataUrl) {
                        // Do not show the item if BrApp/CCT opens data: url as it could potentially
                        // cause a security issue.
                        linkGroup.add(createListItem(Item.OPEN_IN_EPHEMERAL_TAB));
                    }
                }
                if (shouldShowAskGeminiForLink()) {
                    showAskGeminiForLink = true;
                    askGeminiDefaultIndex = linkGroup.size();
                }
            }
            if (!MailTo.isMailTo(mParams.getLinkUrl().getSpec())
                    && !UrlUtilities.isTelScheme(mParams.getLinkUrl())) {
                linkGroup.add(createListItem(Item.COPY_LINK_ADDRESS));
                if (!mParams.getLinkText().trim().isEmpty()
                        && !mParams.isImage()
                        && !mParams.isCanvas()) {
                    linkGroup.add(createListItem(Item.COPY_LINK_TEXT));
                }
            }
            int askGeminiAfterCopyIndex = linkGroup.size();
            if (areMandatoryFlowsCompleted(getProfile())) {
                if (!mItemDelegate.isIncognito()
                        && UrlUtilities.isDownloadableScheme(mParams.getLinkUrl())
                        && (mMode != ContextMenuMode.THIN_WEB_VIEW
                                || mItemDelegate.supportsSaveLinkAs())) {
                    linkGroup.add(
                            createListItem(
                                    Item.SAVE_LINK_AS,
                                    /* showInProductHelp= */ false,
                                    !mIsDownloadRestrictedByPolicy));
                }
                if (mMode == ContextMenuMode.CUSTOM_TAB) {
                    boolean displayedAction = false;
                    for (CustomContentAction action : mCustomContentActions) {
                        if (action.getTargetType() == CustomTabsIntent.CONTENT_TARGET_TYPE_LINK) {
                            displayedAction = true;
                            mCustomActionMap.put(nextCustomMenuItemId, action);
                            linkGroup.add(createCustomListItem(action, nextCustomMenuItemId));
                            nextCustomMenuItemId++;
                        }
                    }
                    if (displayedAction) {
                        RecordHistogram.recordEnumeratedHistogram(
                                UMA_CONTEXTUAL_CUSTOM_ACTION_TYPE_DISPLAYED,
                                ContextualCustomActionType.LINK,
                                ContextualCustomActionType.COUNT);
                    }
                }
                if (!mParams.isImage()
                        && !mParams.isCanvas()
                        && BookmarkUtils.isReadingListSupported(mParams.getLinkUrl())
                        && (mMode != ContextMenuMode.THIN_WEB_VIEW
                                || mItemDelegate.supportsReadLater())) {
                    linkGroup.add(createListItem(Item.READ_LATER));
                }
                if (enableShareFromContextMenu()) {
                    linkGroup.add(createShareListItem(Item.SHARE_LINK, Item.DIRECT_SHARE_LINK));
                }
                if (UrlUtilities.isTelScheme(mParams.getLinkUrl())) {
                    if (mItemDelegate.supportsCall()) {
                        linkGroup.add(createListItem(Item.CALL));
                    }
                    if (mItemDelegate.supportsSendTextMessage()) {
                        linkGroup.add(createListItem(Item.SEND_MESSAGE));
                    }
                    if (mItemDelegate.supportsAddToContacts()) {
                        linkGroup.add(createListItem(Item.ADD_TO_CONTACTS));
                    }
                }
                if (MailTo.isMailTo(mParams.getLinkUrl().getSpec())) {
                    if (mItemDelegate.supportsSendEmailMessage()) {
                        linkGroup.add(createListItem(Item.SEND_MESSAGE));
                    }
                    if (!TextUtils.isEmpty(MailTo.parse(mParams.getLinkUrl().getSpec()).getTo())
                            && mItemDelegate.supportsAddToContacts()) {
                        linkGroup.add(createListItem(Item.ADD_TO_CONTACTS));
                    }
                }
            }
            if (UrlUtilities.isTelScheme(mParams.getLinkUrl())
                    || (MailTo.isMailTo(mParams.getLinkUrl().getSpec())
                            && !TextUtils.isEmpty(
                                    MailTo.parse(mParams.getLinkUrl().getSpec()).getTo()))) {
                linkGroup.add(createListItem(Item.COPY));
            }
            if (showAskGeminiForLink) {
                addAskGeminiToLinkGroup(linkGroup, askGeminiDefaultIndex, askGeminiAfterCopyIndex);
            }
            if (!linkGroup.isEmpty()) {
                groupedItems.add(linkGroup);
            }
        }

        if (mParams.isImage() && areMandatoryFlowsCompleted(getProfile())) {
            ModelList imageGroup = new ModelList();
            boolean isSrcDownloadableScheme =
                    UrlUtilities.isDownloadableScheme(mParams.getSrcUrl());
            // Avoid showing open image option for same image which is already opened.
            if ((mMode == ContextMenuMode.CUSTOM_TAB || mMode == ContextMenuMode.NETWORK_BOUND_TAB)
                    && !mItemDelegate.getPageUrl().equals(mParams.getSrcUrl())) {
                imageGroup.add(createListItem(Item.OPEN_IMAGE));
            }
            if (mItemDelegate.supportsOpenImageInNewTab()) {
                imageGroup.add(createListItem(Item.OPEN_IMAGE_IN_NEW_TAB));
            }
            if (mItemDelegate.supportsOpenInEphemeralTab()
                    && EphemeralTabCoordinator.isSupported()
                    && !mParams.getSrcUrl().getScheme().equals(UrlConstants.DATA_SCHEME)) {
                imageGroup.add(createListItem(Item.OPEN_IMAGE_IN_EPHEMERAL_TAB));
            }
            imageGroup.add(createListItem(Item.COPY_IMAGE));
            if (shouldShowSaveImage(isSrcDownloadableScheme)) {
                imageGroup.add(
                        createListItem(
                                Item.SAVE_IMAGE,
                                /* showInProductHelp= */ false,
                                !mIsDownloadRestrictedByPolicy));
            }

            if (mMode == ContextMenuMode.CUSTOM_TAB) {
                boolean displayedAction = false;
                for (CustomContentAction action : mCustomContentActions) {
                    if (action.getTargetType() == CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE) {
                        displayedAction = true;
                        mCustomActionMap.put(nextCustomMenuItemId, action);
                        imageGroup.add(createCustomListItem(action, nextCustomMenuItemId));
                        nextCustomMenuItemId++;
                    }
                }
                if (displayedAction) {
                    RecordHistogram.recordEnumeratedHistogram(
                            UMA_CONTEXTUAL_CUSTOM_ACTION_TYPE_DISPLAYED,
                            ContextualCustomActionType.IMAGE,
                            ContextualCustomActionType.COUNT);
                }
            }

            if (mItemDelegate.supportsSearchByImage()) {
                if (checkSupportsGoogleSearchByImage(isSrcDownloadableScheme)) {
                    // Determine which image search menu item would be shown.
                    @Nullable
                    @LensMetrics.LensSupportStatus
                    Integer supportStatus =
                            LensSupportStatusHelper.getLensSupportStatus(
                                    getProfile(), mItemDelegate.isIncognito());
                    if (supportStatus != null) {
                        LensMetrics.recordLensSupportStatus(
                                LENS_SUPPORT_STATUS_HISTOGRAM_NAME, supportStatus);
                    }

                    boolean shouldShowSearchImageWithLens =
                            (supportStatus != null
                                            && supportStatus
                                                    == LensMetrics.LensSupportStatus
                                                            .LENS_SEARCH_SUPPORTED)
                                    || shouldShowLensOverlay();
                    if (shouldShowSearchImageWithLens) {
                        imageGroup.add(createListItem(Item.SEARCH_IMAGE_WITH_GOOGLE_LENS));
                        maybeRecordUkmLensShown();
                    } else {
                        imageGroup.add(createListItem(Item.SEARCH_BY_IMAGE));
                    }
                } else {
                    LensMetrics.recordLensSupportStatus(
                            LENS_SUPPORT_STATUS_HISTOGRAM_NAME,
                            LensMetrics.LensSupportStatus.SEARCH_BY_IMAGE_UNAVAILABLE);
                }
            }

            if (enableShareFromContextMenu()) {
                imageGroup.add(createShareListItem(Item.SHARE_IMAGE, Item.DIRECT_SHARE_IMAGE));
            }

            if (ContextualTasksUtils.shouldShowAskGoogleEntryPoint(
                    getTab(), ChromeFeatureList.sContextualTasksEntryPointsImageContextMenu)) {
                imageGroup.add(createListItem(Item.ASK_GOOGLE_ABOUT_IMAGE));
            }

            if (shouldShowAskGeminiForImage()) {
                imageGroup.add(createListItem(Item.ASK_GEMINI_IMAGE));
                mShownGlicSources.add(GlicInvocationSource.SHARED_IMAGE);
            }

            groupedItems.add(imageGroup);
        }

        if (mParams.isCanvas()
                && shouldShowCanvasContextMenu()
                && areMandatoryFlowsCompleted(getProfile())) {
            ModelList canvasGroup = new ModelList();
            boolean hasImageContents = mParams.hasImageContents();
            canvasGroup.add(
                    createListItem(
                            Item.COPY_IMAGE,
                            /* showInProductHelp= */ false,
                            /* enabled= */ hasImageContents));
            if (mMode != ContextMenuMode.THIN_WEB_VIEW || mItemDelegate.supportsSaveImage()) {
                canvasGroup.add(
                        createListItem(
                                Item.SAVE_IMAGE,
                                /* showInProductHelp= */ false,
                                /* enabled= */ hasImageContents && !mIsDownloadRestrictedByPolicy));
            }
            if (enableShareFromContextMenu()) {
                canvasGroup.add(
                        createShareListItem(
                                Item.SHARE_IMAGE,
                                Item.DIRECT_SHARE_IMAGE,
                                /* enabled= */ hasImageContents));
            }
            groupedItems.add(canvasGroup);
        }

        if (mParams.isVideo() && areMandatoryFlowsCompleted(getProfile())) {
            ModelList videoGroup = new ModelList();
            if (mParams.canSaveMedia()
                    && UrlUtilities.isDownloadableScheme(mParams.getSrcUrl())
                    && mMode != ContextMenuMode.THIN_WEB_VIEW) {
                videoGroup.add(
                        createListItem(
                                Item.SAVE_VIDEO,
                                /* showInProductHelp= */ false,
                                !mIsDownloadRestrictedByPolicy));
            }
            if (!mParams.isEncrypted() && mParams.hasReadableVideoFrame()) {
                if (ChromeFeatureList.sContextMenuCopyVideoFrame.isEnabled()) {
                    videoGroup.add(
                            createListItem(
                                    Item.COPY_VIDEO_FRAME,
                                    /* showInProductHelp= */ false,
                                    /* enabled= */ true));
                }
                if (ChromeFeatureList.sContextMenuDownloadVideoFrame.isEnabled()
                        && mMode != ContextMenuMode.THIN_WEB_VIEW) {
                    videoGroup.add(
                            createListItem(
                                    Item.DOWNLOAD_VIDEO_FRAME,
                                    /* showInProductHelp= */ false,
                                    /* enabled= */ !mIsDownloadRestrictedByPolicy));
                }
            }

            if (mParams.canPictureInPicture()
                    && ChromeFeatureList.isEnabled(
                            ChromeFeatureList.CONTEXT_MENU_PICTURE_IN_PICTURE_ANDROID)) {
                int titleResId =
                        mParams.isPictureInPicture()
                                ? R.string.contextmenu_exit_picture_in_picture
                                : R.string.contextmenu_picture_in_picture;
                videoGroup.add(
                        createListItem(
                                Item.PICTURE_IN_PICTURE,
                                mContext.getString(titleResId),
                                /* enabled= */ true));
            }
            if (!videoGroup.isEmpty()) {
                groupedItems.add(videoGroup);
            }
        }

        if (mParams.getOpenedFromHighlight()) {
            ModelList sharedHighlightingGroup = new ModelList();
            if (mMode == ContextMenuMode.NORMAL && shouldOfferShareHighlight()) {
                sharedHighlightingGroup.add(createListItem(Item.SHARE_HIGHLIGHT));
            }
            sharedHighlightingGroup.add(createListItem(Item.REMOVE_HIGHLIGHT));
            if (mMode == ContextMenuMode.NORMAL) {
                sharedHighlightingGroup.add(createListItem(Item.LEARN_MORE));
            }
            groupedItems.add(sharedHighlightingGroup);
        }

        // Only add below items to the front of link group iff it's in the CUSTOM_TAB or WEB_APP
        // mode.
        if ((mMode == ContextMenuMode.WEB_APP || mMode == ContextMenuMode.CUSTOM_TAB)
                && areMandatoryFlowsCompleted(getProfile())) {
            ModelList items =
                    groupedItems.isEmpty()
                            ? new ModelList()
                            : groupedItems.get(
                                    mMode == ContextMenuMode.CUSTOM_TAB
                                            ? 0
                                            : groupedItems.size() - 1);
            if (UrlUtilities.isAcceptedScheme(mParams.getUrl())) {
                if (mMode == ContextMenuMode.WEB_APP) {
                    items.add(createListItem(Item.OPEN_IN_CHROME));
                } else if (mMode == ContextMenuMode.CUSTOM_TAB && !mItemDelegate.isIncognito()) {
                    boolean addNewEntries =
                            !UrlUtilities.isInternalScheme(mParams.getUrl())
                                    && !isEmptyUrl(mParams.getUrl());
                    if (isDefaultBrowser() && addNewEntries) {
                        if (mItemDelegate.isIncognitoSupported()) {
                            items.add(0, createListItem(Item.OPEN_IN_CHROME_INCOGNITO_TAB));
                        }
                        items.add(0, createListItem(Item.OPEN_IN_NEW_CHROME_TAB));
                    } else if (addNewEntries && UrlUtilities.isAcceptedScheme(mParams.getUrl())) {
                        items.add(0, createListItem(Item.OPEN_IN_BROWSER_ID));
                    }
                }
            }
            if (groupedItems.isEmpty() && !items.isEmpty()) {
                groupedItems.add(items);
            }
        }

        if (mMode != ContextMenuMode.THIN_WEB_VIEW) {
            ModelList modelList = mParams.getMenuModelBridge().populateModelList();
            if (!modelList.isEmpty()) groupedItems.add(modelList);
        }

        if (shouldShowDeveloperMenu() && areMandatoryFlowsCompleted(getProfile())) {
            ModelList developerGroup = new ModelList();
            if (mMode != ContextMenuMode.THIN_WEB_VIEW) {
                if (mParams.isPage()
                        && shouldShowEmptySpaceContextMenu()
                        && shouldShowViewPageSourceMenu()) {
                    developerGroup.add(createListItem(Item.VIEW_PAGE_SOURCE));
                }
            }
            if ((mMode != ContextMenuMode.THIN_WEB_VIEW || mItemDelegate.supportsInspectElement())
                    && !groupedItems.isEmpty()) {
                developerGroup.add(createListItem(Item.INSPECT_ELEMENT));
            }
            if (!developerGroup.isEmpty()) {
                groupedItems.add(developerGroup);
            }
        }

        return groupedItems;
    }

    @Override
    public boolean isIncognito() {
        return mItemDelegate.isIncognito();
    }

    @Override
    public String getPageTitle() {
        return mItemDelegate.getPageTitle();
    }

    @Override
    public boolean onItemSelected(int itemId) {
        if (mCustomActionMap.get(itemId) != null) {
            final CustomContentAction action = mCustomActionMap.get(itemId);

            assert action != null;

            final PendingIntent pendingIntent = action.getPendingIntent();

            if (action.getTargetType() == CustomTabsIntent.CONTENT_TARGET_TYPE_LINK) {
                RecordHistogram.recordEnumeratedHistogram(
                        UMA_CONTEXTUAL_CUSTOM_ACTION_TYPE_SELECTED,
                        ContextualCustomActionType.LINK,
                        ContextualCustomActionType.COUNT);

                Intent intent = new Intent();
                intent.putExtra(
                        CustomTabsIntent.EXTRA_CLICKED_CONTENT_TARGET_TYPE,
                        CustomTabsIntent.CONTENT_TARGET_TYPE_LINK);
                intent.putExtra(
                        CustomTabsIntent.EXTRA_TRIGGERED_CUSTOM_CONTENT_ACTION_ID, action.getId());
                intent.putExtra(
                        CustomTabsIntent.EXTRA_CONTEXT_LINK_URL, mParams.getLinkUrl().getSpec());
                intent.putExtra(CustomTabsIntent.EXTRA_CONTEXT_LINK_TEXT, mParams.getLinkText());
                try {
                    mPendingIntentSender.send(pendingIntent, mContext, 0, intent);
                } catch (PendingIntent.CanceledException e) {
                    Log.e(
                            TAG,
                            "Sending the pending intent for the selected link contextual menu item"
                                    + " failed.",
                            e);
                }
            } else if (action.getTargetType() == CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE) {
                RecordHistogram.recordEnumeratedHistogram(
                        UMA_CONTEXTUAL_CUSTOM_ACTION_TYPE_SELECTED,
                        ContextualCustomActionType.IMAGE,
                        ContextualCustomActionType.COUNT);

                mNativeDelegate.retrieveImageForShare(
                        ContextMenuImageFormat.ORIGINAL,
                        (Uri imageUri) -> {
                            Intent intent = new Intent();
                            if (imageUri == null) {
                                Log.w(
                                        TAG,
                                        "Image retrieval failed. Sending action without image"
                                                + " data.");
                            } else {
                                intent.putExtra(
                                        CustomTabsIntent.EXTRA_CONTEXT_IMAGE_DATA_URI, imageUri);
                            }
                            intent.putExtra(
                                    CustomTabsIntent.EXTRA_CLICKED_CONTENT_TARGET_TYPE,
                                    CustomTabsIntent.CONTENT_TARGET_TYPE_IMAGE);
                            intent.putExtra(
                                    CustomTabsIntent.EXTRA_TRIGGERED_CUSTOM_CONTENT_ACTION_ID,
                                    action.getId());
                            intent.putExtra(
                                    CustomTabsIntent.EXTRA_CONTEXT_IMAGE_DATA_URI, imageUri);
                            intent.putExtra(
                                    CustomTabsIntent.EXTRA_CONTEXT_IMAGE_URL,
                                    mParams.getSrcUrl().getSpec());
                            intent.putExtra(
                                    CustomTabsIntent.EXTRA_CONTEXT_IMAGE_ALT_TEXT,
                                    getTitleOrGuessIfNotPresent());
                            mItemDelegate.getPageTitle();
                            intent.putExtra(
                                    CustomTabsIntent.EXTRA_CONTEXT_PAGE_TITLE,
                                    mItemDelegate.getPageTitle());

                            intent.setData(Uri.parse(mItemDelegate.getPageUrl().getSpec()));

                            try {
                                mPendingIntentSender.send(pendingIntent, mContext, 0, intent);
                            } catch (PendingIntent.CanceledException e) {
                                Log.e(
                                        TAG,
                                        "Sending the pending intent for the selected image"
                                                + " contextual menu item failed.",
                                        e);
                            }
                        });
            }
            return true;
        }
        if (itemId == R.id.contextmenu_copy_image) {
            recordContextMenuSelection(ContextMenuUma.Action.COPY_IMAGE);
            copyImageToClipboard();
        } else if (itemId == R.id.contextmenu_copy_video_frame) {
            recordContextMenuSelection(ContextMenuUma.Action.COPY_VIDEO_FRAME);
            copyVideoFrameToClipboard();
        } else if (itemId == R.id.contextmenu_download_video_frame) {
            recordContextMenuSelection(ContextMenuUma.Action.DOWNLOAD_VIDEO_FRAME);
            if (mIsDownloadRestrictedByPolicy) {
                showDownloadRestrictedToast();
            } else {
                downloadVideoFrame();
            }
        } else if (itemId == R.id.contextmenu_copy_link_address) {
            recordContextMenuSelection(ContextMenuUma.Action.COPY_LINK_ADDRESS);
            copyLinkUrlIfAllowedByPolicy(
                    () ->
                            mItemDelegate.onSaveToClipboard(
                                    mParams.getUnfilteredLinkUrl().getSpec(),
                                    TabContextMenuItemDelegate.ClipboardType.LINK_URL));
        } else if (itemId == R.id.contextmenu_call) {
            recordContextMenuSelection(ContextMenuUma.Action.CALL);
            mItemDelegate.onCall(mParams.getLinkUrl());
        } else if (itemId == R.id.contextmenu_send_message) {
            if (MailTo.isMailTo(mParams.getLinkUrl().getSpec())) {
                recordContextMenuSelection(ContextMenuUma.Action.SEND_EMAIL);
                mItemDelegate.onSendEmailMessage(mParams.getLinkUrl());
            } else if (UrlUtilities.isTelScheme(mParams.getLinkUrl())) {
                recordContextMenuSelection(ContextMenuUma.Action.SEND_TEXT_MESSAGE);
                mItemDelegate.onSendTextMessage(mParams.getLinkUrl());
            }
        } else if (itemId == R.id.contextmenu_add_to_contacts) {
            recordContextMenuSelection(ContextMenuUma.Action.ADD_TO_CONTACTS);
            mItemDelegate.onAddToContacts(mParams.getLinkUrl());
        } else if (itemId == R.id.contextmenu_copy) {
            if (MailTo.isMailTo(mParams.getLinkUrl().getSpec())) {
                String email = MailTo.parse(mParams.getLinkUrl().getSpec()).getTo();
                if (!TextUtils.isEmpty(email)) {
                    recordContextMenuSelection(ContextMenuUma.Action.COPY_EMAIL_ADDRESS);
                    copyLinkTextIfAllowedByPolicy(
                            email,
                            () ->
                                    mItemDelegate.onSaveToClipboard(
                                            email,
                                            TabContextMenuItemDelegate.ClipboardType.LINK_URL));
                }
            } else if (UrlUtilities.isTelScheme(mParams.getLinkUrl())) {
                recordContextMenuSelection(ContextMenuUma.Action.COPY_PHONE_NUMBER);
                copyLinkTextIfAllowedByPolicy(
                        UrlUtilities.getTelNumber(mParams.getLinkUrl()),
                        () ->
                                mItemDelegate.onSaveToClipboard(
                                        UrlUtilities.getTelNumber(mParams.getLinkUrl()),
                                        TabContextMenuItemDelegate.ClipboardType.LINK_URL));
            }
        } else if (itemId == R.id.contextmenu_copy_link_text) {
            recordContextMenuSelection(ContextMenuUma.Action.COPY_LINK_TEXT);
            copyLinkTextIfAllowedByPolicy(
                    mParams.getLinkText(),
                    () ->
                            mItemDelegate.onSaveToClipboard(
                                    mParams.getLinkText(),
                                    TabContextMenuItemDelegate.ClipboardType.LINK_TEXT));
        } else if (itemId == R.id.contextmenu_save_image) {
            recordContextMenuSelection(ContextMenuUma.Action.SAVE_IMAGE);
            // In ThinWebView, images might be rendered using local blob URIs (e.g.
            // blob:https://...),
            // which cannot be downloaded directly. Fall back to the permanent link URL if valid.
            GURL url =
                    (mMode == ContextMenuMode.THIN_WEB_VIEW
                                    && mParams.getLinkUrl() != null
                                    && mParams.getLinkUrl().isValid()
                                    && !mParams.getLinkUrl().isEmpty())
                            ? mParams.getLinkUrl()
                            : mParams.getSrcUrl();
            if (mIsDownloadRestrictedByPolicy) {
                showDownloadRestrictedToast();
            } else if (mItemDelegate.startDownload(url, /* isLink= */ false)) {
                mNativeDelegate.startDownload(url, /* isMedia= */ true);
            }
        } else if (itemId == R.id.contextmenu_save_video) {
            recordContextMenuSelection(ContextMenuUma.Action.SAVE_VIDEO);
            if (mIsDownloadRestrictedByPolicy) {
                showDownloadRestrictedToast();
            } else if (mItemDelegate.startDownload(mParams.getSrcUrl(), /* isLink= */ false)) {
                mNativeDelegate.startDownload(mParams.getSrcUrl(), /* isMedia= */ true);
            }
        } else if (itemId == R.id.contextmenu_save_link_as) {
            recordContextMenuSelection(ContextMenuUma.Action.SAVE_LINK);
            GURL url = mParams.getUnfilteredLinkUrl();
            if (mIsDownloadRestrictedByPolicy) {
                showDownloadRestrictedToast();
            } else if (mItemDelegate.startDownload(url, /* isLink= */ true)) {
                mNativeDelegate.startDownload(url, /* isMedia= */ false);
            }
        } else if (itemId == R.id.contextmenu_save_page) {
            recordContextMenuSelection(ContextMenuUma.Action.SAVE_PAGE);
            if (mIsDownloadRestrictedByPolicy) {
                showDownloadRestrictedToast();
            } else {
                mItemDelegate.startDownloadPage(mContext);
            }
        } else if (itemId == R.id.contextmenu_share_page) {
            recordContextMenuSelection(ContextMenuUma.Action.SHARE_PAGE);
            // TODO(crbug.com/40549331): Migrate ShareParams to GURL.
            ShareParams linkShareParams =
                    new ShareParams.Builder(
                                    getWindow(),
                                    ContextMenuUtils.getAltText(mParams),
                                    mParams.getPageUrl().getSpec())
                            .build();
            assumeNonNull(mShareDelegateSupplier.get())
                    .share(
                            linkShareParams,
                            new ChromeShareExtras.Builder().setSaveLastUsed(true).build(),
                            ShareOrigin.CONTEXT_MENU);
        } else if (itemId == R.id.contextmenu_print_page) {
            recordContextMenuSelection(ContextMenuUma.Action.PRINT_PAGE);
            mItemDelegate.startPrint();
        } else if (itemId == R.id.contextmenu_search_tab_with_google_lens) {
            recordContextMenuSelection(ContextMenuUma.Action.SEARCH_TAB_WITH_GOOGLE_LENS);
            Tab tab = getTab();
            if (tab != null) {
                LensOverlayCoordinator.getOrCreateForTab(tab)
                        .start(LensOverlayInvocationSource.CONTEXT_MENU);
            }
            // Shared with incognito, so it is stored in the original profile.
            UserPrefs.get(getProfile().getOriginalProfile())
                    .setBoolean(Pref.CONTEXT_MENU_SEARCH_TAB_WITH_GOOGLE_LENS_CLICKED, true);
        } else if (itemId == R.id.contextmenu_ask_google_about_page) {
            recordContextMenuSelection(ContextMenuUma.Action.ASK_GOOGLE_ABOUT_PAGE);
            ContextualTasksUtils.openAskGoogleAboutThisPage(
                    getTab(),
                    LensOverlayInvocationSource.CONTENT_AREA_CONTEXT_MENU_PAGE_ASK_GOOGLE);
        } else if (itemId == R.id.contextmenu_ask_google_about_image) {
            recordContextMenuSelection(ContextMenuUma.Action.ASK_GOOGLE_ABOUT_IMAGE);
            ContextualTasksUtils.openAskGoogleAboutThisImage(
                    getTab(), mNativeDelegate.getRenderFrameHost(), getTitleOrGuessIfNotPresent());
        } else if (itemId == R.id.contextmenu_send_tab_to_self) {
            recordContextMenuSelection(ContextMenuUma.Action.SEND_TAB_TO_SELF);
            Tab tab = getTab();
            if (tab != null) {
                assumeNonNull(mShareDelegateSupplier.get()).sendTabToSelf(tab);
            }
        } else if (itemId == R.id.contextmenu_translate) {
            recordContextMenuSelection(ContextMenuUma.Action.TRANSLATE);
            Tab tab = getTab();
            if (tab != null) {
                TranslateBridge.translateTabWhenReady(tab);
            }
        } else if (itemId == R.id.contextmenu_create_qr_code) {
            recordContextMenuSelection(ContextMenuUma.Action.CREATE_QR_CODE);
            WindowAndroid window = getWindow();
            if (window != null) {
                Activity activity = window.getActivity().get();
                if (activity != null) {
                    QrCodeCoordinator qrCodeCoordinator =
                            new QrCodeCoordinator(
                                    activity, mParams.getPageUrl().getSpec(), window, getProfile());
                    qrCodeCoordinator.show();
                }
            }
        } else if (itemId == R.id.contextmenu_share_link) {
            recordContextMenuSelection(ContextMenuUma.Action.SHARE_LINK);
            // TODO(crbug.com/40549331): Migrate ShareParams to GURL.
            ShareParams linkShareParams =
                    new ShareParams.Builder(
                                    getWindow(),
                                    ContextMenuUtils.getAltText(mParams),
                                    mParams.getUrl().getSpec())
                            .build();
            assumeNonNull(mShareDelegateSupplier.get())
                    .share(
                            linkShareParams,
                            new ChromeShareExtras.Builder()
                                    .setSaveLastUsed(true)
                                    .setRenderFrameHost(mNativeDelegate.getRenderFrameHost())
                                    .build(),
                            ShareOrigin.CONTEXT_MENU);
        } else if (itemId == R.id.contextmenu_direct_share_link) {
            recordContextMenuSelection(ContextMenuUma.Action.DIRECT_SHARE_LINK);
            final ShareParams shareParams =
                    new ShareParams.Builder(
                                    getWindow(),
                                    ContextMenuUtils.getAltText(mParams),
                                    mParams.isAnchor()
                                            ? mParams.getUrl().getSpec()
                                            : mParams.getPageUrl().getSpec())
                            .build();
            assumeNonNull(mShareDelegateSupplier.get())
                    .share(
                            shareParams,
                            new ChromeShareExtras.Builder()
                                    .setShareDirectly(true)
                                    .setRenderFrameHost(mNativeDelegate.getRenderFrameHost())
                                    .build(),
                            ShareOrigin.CONTEXT_MENU);
        } else if (itemId == R.id.contextmenu_search_image_with_google_lens) {
            recordContextMenuSelection(ContextMenuUma.Action.SEARCH_WITH_GOOGLE_LENS);
            // The Image Entry Point only triggers the Lens Overlay flow when the "WebUI"
            // implementation is explicitly enabled via flags. Otherwise, it falls back
            // to the AGSA Intent-based flow.
            if (shouldShowLensOverlay() && LensOverlayCoordinator.isWebUiImplementationEnabled()) {
                Tab tab = getTab();
                if (tab != null) {
                    LensOverlayCoordinator.getOrCreateForTab(tab)
                            .start(LensOverlayInvocationSource.CONTEXT_MENU);
                }
            } else {
                searchWithGoogleLens(LensEntryPoint.CONTEXT_MENU_SEARCH_MENU_ITEM);
            }
        } else if (itemId == R.id.contextmenu_search_by_image) {
            LensMetrics.recordAmbientSearchQuery(
                    LensMetrics.AmbientSearchEntryPoint.CONTEXT_MENU_SEARCH_IMAGE_WITH_WEB);
            recordContextMenuSelection(ContextMenuUma.Action.SEARCH_BY_IMAGE);
            mNativeDelegate.searchForImage();
        } else if (itemId == R.id.contextmenu_share_image) {
            recordContextMenuSelection(ContextMenuUma.Action.SHARE_IMAGE);
            shareImage();
        } else if (itemId == R.id.contextmenu_direct_share_image) {
            recordContextMenuSelection(ContextMenuUma.Action.DIRECT_SHARE_IMAGE);
            mNativeDelegate.retrieveImageForShare(
                    mParams.isCanvas()
                            ? ContextMenuImageFormat.PNG
                            : ContextMenuImageFormat.ORIGINAL,
                    (Uri uri) -> {
                        Profile profile = getProfile();
                        if (profile == null) return;
                        ComponentName lastShareComponent =
                                ShareHelper.getLastShareComponentName(profile);
                        assert lastShareComponent != null;
                        ShareParams params =
                                new ShareParams.Builder(getWindow(), mParams.getTitleText(), "")
                                        .setSingleImageUri(uri)
                                        .build();
                        ShareHelper.shareDirectly(params, lastShareComponent, profile, false);
                    });
        } else if (itemId == R.id.contextmenu_open_in_browser_id) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_BROWSER);
            mItemDelegate.onOpenInDefaultBrowser(mParams.getUrl());
        } else if (itemId == R.id.contextmenu_share_highlight) {
            recordContextMenuSelection(ContextMenuUma.Action.SHARE_HIGHLIGHT);
            shareHighlighting();
        } else if (itemId == R.id.contextmenu_remove_highlight) {
            recordContextMenuSelection(ContextMenuUma.Action.REMOVE_HIGHLIGHT);
            LinkToTextHelper.removeHighlightsAllFrames(mItemDelegate.getWebContents());
        } else if (itemId == R.id.contextmenu_reload) {
            recordContextMenuSelection(ContextMenuUma.Action.RELOAD);
            mItemDelegate.onReloadCurrentTab();
        } else if (itemId == R.id.contextmenu_view_page_source) {
            recordContextMenuSelection(ContextMenuUma.Action.VIEW_PAGE_SOURCE);
            mItemDelegate.getWebContents().getMainFrame().viewSource();
        } else if (itemId == R.id.contextmenu_inspect_element) {
            recordContextMenuSelection(ContextMenuUma.Action.INSPECT_ELEMENT);
            mNativeDelegate.inspectElement(
                    mParams.getTriggeringTouchXDp(), mParams.getTriggeringTouchYDp());
        } else if (itemId == R.id.contextmenu_picture_in_picture) {
            boolean enterPiP = !mParams.isPictureInPicture();
            recordContextMenuSelection(
                    enterPiP
                            ? ContextMenuUma.Action.ENTER_PICTURE_IN_PICTURE
                            : ContextMenuUma.Action.EXIT_PICTURE_IN_PICTURE);
            mNativeDelegate.setPictureInPicture(enterPiP);
        } else if (itemId == R.id.contextmenu_show_interest_in_element) {
            recordContextMenuSelection(ContextMenuUma.Action.SHOW_INTEREST_IN_ELEMENT);
            mNativeDelegate.showInterestInElement();
        } else if (itemId == R.id.contextmenu_open_image_in_new_tab) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IMAGE_IN_NEW_TAB);
            GURL url =
                    (mMode == ContextMenuMode.THIN_WEB_VIEW
                                    && mParams.getLinkUrl() != null
                                    && mParams.getLinkUrl().isValid()
                                    && !mParams.getLinkUrl().isEmpty())
                            ? mParams.getLinkUrl()
                            : mParams.getSrcUrl();
            var additionalNavigationParams = mParams.takeAdditionalNavigationParams();
            verifyGenericCopyImageActionIsAllowedByPolicy(
                    url.getSpec(),
                    (isAllowed) -> {
                        if (isAllowed) {
                            mItemDelegate.onOpenImageInNewTab(
                                    url, mParams.getReferrer(), additionalNavigationParams);
                        } else if (additionalNavigationParams != null) {
                            additionalNavigationParams.destroy();
                        }
                    });
        } else if (itemId == R.id.contextmenu_open_image_in_ephemeral_tab) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IMAGE_IN_EPHEMERAL_TAB);
            GURL url =
                    (mMode == ContextMenuMode.THIN_WEB_VIEW
                                    && mParams.getLinkUrl() != null
                                    && mParams.getLinkUrl().isValid()
                                    && !mParams.getLinkUrl().isEmpty())
                            ? mParams.getLinkUrl()
                            : mParams.getSrcUrl();
            var additionalNavigationParams = mParams.takeAdditionalNavigationParams();
            verifyGenericCopyImageActionIsAllowedByPolicy(
                    url.getSpec(),
                    (isAllowed) -> {
                        if (isAllowed) {
                            String title = getTitleOrGuessIfNotPresent();
                            mItemDelegate.onOpenInEphemeralTab(
                                    url, title, additionalNavigationParams);
                        } else if (additionalNavigationParams != null) {
                            additionalNavigationParams.destroy();
                        }
                    });
        } else if (itemId == R.id.contextmenu_open_in_new_tab) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_NEW_TAB);
            RecordUserAction.record("TabContextMenu.OpenInNewTab");
            mItemDelegate.onOpenInNewTab(
                    mParams.getUrl(),
                    mParams.getReferrer(),
                    /* navigateToTab= */ false,
                    mParams.takeAdditionalNavigationParams());
        } else if (itemId == R.id.contextmenu_open_in_new_tab_in_group) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_NEW_TAB_IN_GROUP);
            RecordUserAction.record("TabContextMenu.OpenInNewTabInGroup");
            mItemDelegate.onOpenInNewTabInGroup(
                    mParams.getUrl(),
                    mParams.getReferrer(),
                    mParams.takeAdditionalNavigationParams());
        } else if (itemId == R.id.contextmenu_open_in_incognito_tab) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_INCOGNITO_TAB);
            mItemDelegate.onOpenInNewIncognitoTab(mParams.getUrl());
        } else if (itemId == R.id.contextmenu_open_in_incognito_window) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_INCOGNITO_WINDOW);
            mItemDelegate.openInIncognitoWindow(mParams.getUrl());
        } else if (itemId == R.id.contextmenu_open_in_other_window) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_OTHER_WINDOW);
            mItemDelegate.openInOtherWindow(
                    mParams.getUrl(),
                    mParams.getReferrer(),
                    mItemDelegate.isIncognito(),
                    /* preferNew= */ false,
                    mParams.takeAdditionalNavigationParams());
        } else if (itemId == R.id.contextmenu_open_in_new_window) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_NEW_WINDOW);
            mItemDelegate.openInOtherWindow(
                    mParams.getUrl(),
                    mParams.getReferrer(),
                    mItemDelegate.isIncognito(),
                    /* preferNew= */ true,
                    mParams.takeAdditionalNavigationParams());
        } else if (itemId == R.id.contextmenu_open_in_split_view) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_SPLIT_VIEW);
            mItemDelegate.onOpenInSplitView(
                    mParams.getUrl(),
                    mParams.getReferrer(),
                    mParams.takeAdditionalNavigationParams());
        } else if (itemId == R.id.contextmenu_open_in_ephemeral_tab) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_EPHEMERAL_TAB);
            mItemDelegate.onOpenInEphemeralTab(
                    mParams.getUrl(),
                    mParams.getLinkText(),
                    mParams.takeAdditionalNavigationParams());
        } else if (itemId == R.id.contextmenu_open_image) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IMAGE);
            mItemDelegate.onOpenImageUrl(
                    mParams.getSrcUrl(),
                    mParams.getReferrer(),
                    mParams.takeAdditionalNavigationParams());
        } else if (itemId == R.id.contextmenu_read_later) {
            recordContextMenuSelection(ContextMenuUma.Action.READ_LATER);
            String title = mParams.getTitleText();
            if (TextUtils.isEmpty(title)) {
                title = mParams.getLinkText();
            }
            mItemDelegate.onReadLater(mParams.getUrl(), title);
        } else if (itemId == R.id.contextmenu_open_in_chrome) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_CHROME);
            mItemDelegate.onOpenInChrome(mParams.getUrl(), mParams.getPageUrl());
        } else if (itemId == R.id.contextmenu_open_in_new_chrome_tab) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_NEW_CHROME_TAB);
            mItemDelegate.onOpenInNewChromeTabFromCct(mParams.getUrl(), false);
        } else if (itemId == R.id.contextmenu_open_in_chrome_incognito_tab) {
            recordContextMenuSelection(ContextMenuUma.Action.OPEN_IN_CHROME_INCOGNITO_TAB);
            mItemDelegate.onOpenInNewChromeTabFromCct(mParams.getUrl(), true);
        } else if (itemId == R.id.contextmenu_learn_more) {
            recordContextMenuSelection(ContextMenuUma.Action.LEARN_MORE);
            mItemDelegate.onOpenInNewTab(
                    new GURL(LinkToTextHelper.SHARED_HIGHLIGHTING_SUPPORT_URL),
                    mParams.getReferrer(),
                    /* navigateToTab= */ true,
                    /* additionalNavigationParams= */ null);
        } else if (itemId == R.id.contextmenu_open_in_reading_mode) {
            recordContextMenuSelection(ContextMenuUma.Action.READING_MODE);
            if (mItemDelegate instanceof TabContextMenuItemDelegate tabDelegate) {
                tabDelegate.onOpenInReadingMode();
            }
        } else if (itemId == R.id.contextmenu_ask_gemini) {
            recordContextMenuSelection(ContextMenuUma.Action.ASK_GEMINI);
            @GlicInvocationSource int source = getAskGeminiInvocationSource();
            Tab askGeminiTab = getTab();
            Profile profile = getProfile();
            if (askGeminiTab != null && profile != null) {
                recordGlicEntryPointClick(profile, source, askGeminiTab);
                mClickedGlicSource = source;
                GlicKeyedServiceHandler.invoke(profile, askGeminiTab, source);
            }
        } else if (itemId == R.id.contextmenu_ask_gemini_image) {
            recordContextMenuSelection(ContextMenuUma.Action.ASK_GEMINI_IMAGE);
            Tab askGeminiImageTab = getTab();
            Profile profile = getProfile();
            if (askGeminiImageTab != null && profile != null) {
                recordGlicEntryPointClick(
                        profile, GlicInvocationSource.SHARED_IMAGE, askGeminiImageTab);
                mClickedGlicSource = GlicInvocationSource.SHARED_IMAGE;
                GlicKeyedServiceHandler.shareContextImage(
                        profile,
                        askGeminiImageTab,
                        mNativeDelegate.getRenderFrameHost(),
                        mParams.getSrcUrl());
            }
        } else {
            onTabBackedItemSelected(itemId);
        }

        return true;
    }

    private void onTabBackedItemSelected(int itemId) {
        assert mItemDelegate instanceof TabContextMenuItemDelegate;
        TabContextMenuItemDelegate tabDelegate = (TabContextMenuItemDelegate) mItemDelegate;

        if (itemId == R.id.contextmenu_back) {
            recordContextMenuSelection(ContextMenuUma.Action.BACK);
            tabDelegate.onCurrentTabGoBack();
        } else if (itemId == R.id.contextmenu_forward) {
            recordContextMenuSelection(ContextMenuUma.Action.FORWARD);
            tabDelegate.onCurrentTabGoForward();
        } else {
            assert false;
        }
    }

    @Override
    public void onMenuClosed() {
        Profile profile = getProfile();
        for (int source : mShownGlicSources) {
            GlicMetrics.recordWebContentsContextMenuResult(
                    profile, source, Objects.equals(mClickedGlicSource, source));
        }
        mShownGlicSources.clear();
        mClickedGlicSource = null;
    }

    @Override
    public boolean hasCustomItems() {
        return !mCustomContentActions.isEmpty();
    }

    private WindowAndroid getWindow() {
        return assertNonNull(mItemDelegate.getWebContents().getTopLevelNativeWindow());
    }

    private void copyLinkUrlIfAllowedByPolicy(Runnable copyIfAllowedRunnable) {
        DataProtectionBridge.verifyCopyUrlIsAllowedByPolicy(
                mParams.getUnfilteredLinkUrl().getSpec(),
                mItemDelegate.getWebContents().getMainFrame(),
                (isAllowed) -> {
                    if (isAllowed) copyIfAllowedRunnable.run();
                });
    }

    private void copyLinkTextIfAllowedByPolicy(String text, Runnable copyIfAllowedRunnable) {
        DataProtectionBridge.verifyCopyTextIsAllowedByPolicy(
                text,
                mItemDelegate.getWebContents().getMainFrame(),
                (isAllowed) -> {
                    if (isAllowed) copyIfAllowedRunnable.run();
                });
    }

    private boolean shouldOfferShareHighlight() {
        // Link-to-text URLs only target the outermost main frame on navigation; offering re-share
        // in subframes or fenced frames would attach the embedder's URL to subframe text instead.
        if (!LinkToTextHelper.isOutermostMainFrame(
                mItemDelegate.getWebContents(), mNativeDelegate.getRenderFrameHost())) {
            return false;
        }
        return LinkToTextBridge.shouldOfferLinkToText(mParams.getPageUrl());
    }

    private void shareHighlighting() {
        // TODO(crbug.com/592802825): Extract highlight text before calling ShareDelegate.share()
        // so ShareParams carries complete text (and triggers text data-protection policy checks).
        ShareParams linkShareParams =
                new ShareParams.Builder(
                                getWindow(), /* title= */ "", mParams.getPageUrl().getSpec())
                        .build();

        assumeNonNull(mShareDelegateSupplier.get())
                .share(
                        linkShareParams,
                        new ChromeShareExtras.Builder()
                                .setSaveLastUsed(true)
                                .setIsReshareHighlightedText(true)
                                .setRenderFrameHost(mNativeDelegate.getRenderFrameHost())
                                .setDetailedContentType(
                                        ChromeShareExtras.DetailedContentType.HIGHLIGHTED_TEXT)
                                .build(),
                        ShareOrigin.MOBILE_ACTION_MODE);
    }

    /** Copy the image, that triggered the current context menu, to system clipboard. */
    private void copyImageToClipboard() {
        mNativeDelegate.retrieveImageForShare(
                mParams.isCanvas() ? ContextMenuImageFormat.PNG : ContextMenuImageFormat.ORIGINAL,
                (Uri uri) -> {
                    WebContents webContents = mItemDelegate.getWebContents();
                    if (webContents == null || webContents.isDestroyed()) return;
                    DataProtectionBridge.verifyCopyImageIsAllowedByPolicy(
                            assertNonNull(uri.getPath()),
                            webContents.getMainFrame(),
                            (isAllowed) -> {
                                if (isAllowed) mItemDelegate.onSaveImageToClipboard(uri);
                            });
                });
    }

    /** Copy the video frame, that triggered the current context menu, to system clipboard. */
    private void copyVideoFrameToClipboard() {
        verifyGenericCopyImageActionIsAllowedByPolicy(
                mParams.getSrcUrl().getSpec(),
                (isAllowed) -> {
                    if (isAllowed) mNativeDelegate.copyVideoFrame();
                });
    }

    /** Download the video frame, that triggered the current context menu, to the device. */
    private void downloadVideoFrame() {
        mNativeDelegate.downloadVideoFrame();
    }

    private void verifyGenericCopyImageActionIsAllowedByPolicy(
            String imageUri, Callback<Boolean> callback) {
        DataProtectionBridge.verifyGenericCopyImageActionIsAllowedByPolicy(
                imageUri, mItemDelegate.getWebContents().getMainFrame(), callback);
    }

    /**
     * Share the image that triggered the current context menu. Package-private, allowing access
     * only from the context menu item to ensure that it will use the right activity set when the
     * menu was displayed.
     */
    private void shareImage() {
        GURL url =
                (mMode == ContextMenuMode.THIN_WEB_VIEW
                                && mParams.getLinkUrl() != null
                                && mParams.getLinkUrl().isValid()
                                && !mParams.getLinkUrl().isEmpty())
                        ? mParams.getLinkUrl()
                        : mParams.getSrcUrl();
        mNativeDelegate.retrieveImageForShare(
                mParams.isCanvas() ? ContextMenuImageFormat.PNG : ContextMenuImageFormat.ORIGINAL,
                (Uri imageUri) -> {
                    ContentResolver contentResolver =
                            ContextUtils.getApplicationContext().getContentResolver();
                    String mimeType = contentResolver.getType(imageUri);
                    assumeNonNull(mimeType);
                    ShareParams imageShareParams =
                            new ShareParams.Builder(
                                            getWindow(),
                                            ContextMenuUtils.getAltText(mParams),
                                            /* url= */ "")
                                    .setSingleImageUri(imageUri)
                                    .setFileContentType(mimeType)
                                    .build();
                    int detailedContentType;
                    if (mimeType.equals("image/gif")) {
                        detailedContentType = ChromeShareExtras.DetailedContentType.GIF;
                    } else {
                        detailedContentType = ChromeShareExtras.DetailedContentType.IMAGE;
                    }
                    assumeNonNull(mShareDelegateSupplier.get())
                            .share(
                                    imageShareParams,
                                    new ChromeShareExtras.Builder()
                                            .setSaveLastUsed(true)
                                            .setImageSrcUrl(url)
                                            .setContentUrl(
                                                    mMode == ContextMenuMode.THIN_WEB_VIEW
                                                            ? url
                                                            : mParams.getPageUrl())
                                            .setDetailedContentType(detailedContentType)
                                            .setRenderFrameHost(
                                                    mNativeDelegate.getRenderFrameHost())
                                            .build(),
                                    ShareOrigin.CONTEXT_MENU);
                });
    }

    /**
     * @return The service that handles TemplateUrls.
     */
    protected TemplateUrlService getTemplateUrlService() {
        return TemplateUrlServiceFactory.getForProfile(getProfile());
    }

    /**
     * Search for the image by intenting to the lens app with the image data attached.
     * @param lensEntryPoint The entry point that launches the Lens app.
     */
    protected void searchWithGoogleLens(@LensEntryPoint int lensEntryPoint) {
        mNativeDelegate.retrieveImageForShare(
                ContextMenuImageFormat.PNG,
                (Uri imageUri) -> {
                    LensIntentParams intentParams = getLensIntentParams(lensEntryPoint, imageUri);
                    LensController.getInstance().startLens(getWindow(), intentParams);
                });
    }

    /**
     * Build the intent params for Lens Context Menu features.
     * @param lensEntryPoint The entry point that launches the Lens app.
     * @param imageUri The image url that the context menu was triggered on.
     * @return A LensIntentParams. Will be used to launch the Lens app.
     */
    @VisibleForTesting
    protected LensIntentParams getLensIntentParams(
            @LensEntryPoint int lensEntryPoint, Uri imageUri) {
        return new LensIntentParams.Builder(lensEntryPoint, isIncognito())
                .withImageUri(imageUri)
                .withImageTitleOrAltText(mParams.getTitleText())
                .withSrcUrl(mParams.getSrcUrl().getValidSpecOrEmpty())
                .withPageUrl(mParams.getPageUrl().getValidSpecOrEmpty())
                .withAccountName(LensIdentityUtils.getAccountName(getProfile()))
                // Unlocking orientation is mainly to help landscape mode (seen in Desktop
                // Android), but made unconditional here for simplicity and consistency.
                .withForceUnlockOrientation(true)
                .build();
    }

    @Override
    public @Nullable ChipDelegate getChipDelegate() {
        return null;
    }

    private static boolean isDefaultBrowser() {
        return sIsDefaultBrowserForTesting != null
                ? sIsDefaultBrowserForTesting
                : ChromeSharedPreferences.getInstance()
                        .readBoolean(ChromePreferenceKeys.CHROME_DEFAULT_BROWSER, false);
    }

    /**
     * Checks whether a url is empty or blank.
     *
     * @param url The url need to be checked.
     * @return True if the url is empty or "about:blank".
     */
    private static boolean isEmptyUrl(GURL url) {
        return url == null
                || url.isEmpty()
                || url.getSpec().equals(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
    }

    /** Record a UMA ping and a UKM ping if enabled. */
    protected void recordContextMenuSelection(int actionId) {
        ContextMenuUma.record(mParams, actionId);

        if (mParams.getOpenedFromInterestFor()) {
            // Additionally record `interestfor` activations in a separate category,
            // "LinkWithInterestFor", which only records activations from links that
            // have the `interestfor` attribute.
            String histogramName = "ContextMenu.SelectedOptionAndroid.LinkWithInterestFor";
            ContextMenuUma.recordWithManualName(histogramName, actionId);
        }
    }

    private @Nullable Tab getTab() {
        if (mItemDelegate instanceof TabContextMenuItemDelegate tabDelegate) {
            return tabDelegate.getTab();
        }
        return null;
    }

    private boolean shouldShowLensOverlay() {
        return LensOverlayTabHelper.shouldShowLensOverlay(getTab());
    }

    private ListItem createListItem(@Item int item) {
        return createListItem(item, /* showInProductHelp= */ false, /* enabled= */ true);
    }

    private ListItem createListItem(@Item int item, boolean showInProductHelp, boolean enabled) {
        CharSequence title =
                ChromeContextMenuItem.getTitle(mContext, getProfile(), item, showInProductHelp);
        return createListItem(item, title, enabled);
    }

    private ListItem createManagedListItem(@Item int item, boolean isDisabledByPolicy) {
        ListItem listItem =
                createListItem(
                        item, /* showInProductHelp= */ false, /* enabled= */ !isDisabledByPolicy);
        if (isDisabledByPolicy) {
            listItem.model.set(ListMenuItemProperties.START_ICON_ID, R.drawable.ic_domain);
        }
        return listItem;
    }

    private ListItem createListItem(@Item int item, CharSequence title, boolean enabled) {
        int menuItemId = ChromeContextMenuItem.getMenuId(item);
        final PropertyModel model = buildListItemModel(title, menuItemId, enabled);
        return new ListItem(ListItemType.MENU_ITEM, model);
    }

    private ListItem createCustomListItem(CustomContentAction action, int customMenuItemId) {
        final PropertyModel model =
                buildListItemModel(action.getLabel(), customMenuItemId, /* enabled= */ true);
        return new ListItem(ListItemType.MENU_ITEM, model);
    }

    /**
     * The base method for creating a PropertyModel for a standard context menu item. All other
     * createListItem helpers should call this.
     *
     * @param title The user-visible text for the menu item.
     * @param menuItemId The ID for the menu item.
     * @param enabled Whether the item should be enabled.
     * @return A {@link PropertyModel} for the menu item.
     */
    private PropertyModel buildListItemModel(CharSequence title, int menuItemId, boolean enabled) {
        return new PropertyModel.Builder(ListMenuItemProperties.ALL_KEYS)
                // TODO(crbug.com/427797271): Try to narrow down the used properties after
                // implementing extension-injected context menu items for selected text.
                .with(MENU_ITEM_ID, menuItemId)
                .with(TITLE, title)
                .with(ENABLED, enabled)
                .with(TEXT_APPEARANCE_ID, BrowserUiListMenuUtils.getDefaultTextAppearanceStyle())
                .with(SHORTCUT_TEXT, KeyboardShortcuts.getShortcutText(mContext, menuItemId))
                .build();
    }

    private ListItem createShareListItem(@Item int item, @Item int iconButtonItem) {
        return createShareListItem(item, iconButtonItem, /* enabled= */ true);
    }

    private ListItem createShareListItem(
            @Item int item, @Item int iconButtonItem, boolean enabled) {
        final boolean isLink = (item == Item.SHARE_LINK || item == Item.SHARE_PAGE);
        final Pair<@Nullable Drawable, @Nullable CharSequence> shareInfo =
                enabled ? createRecentShareAppInfo(getProfile(), isLink) : Pair.create(null, null);
        final PropertyModel model =
                new PropertyModel.Builder(ContextMenuItemWithIconButtonProperties.ALL_KEYS)
                        .with(MENU_ITEM_ID, ChromeContextMenuItem.getMenuId(item))
                        .with(ENABLED, enabled)
                        .with(
                                TITLE,
                                ChromeContextMenuItem.getTitle(mContext, getProfile(), item, false))
                        .with(END_BUTTON_IMAGE, shareInfo.first)
                        .with(END_BUTTON_CONTENT_DESC, shareInfo.second)
                        .with(END_BUTTON_MENU_ID, ChromeContextMenuItem.getMenuId(iconButtonItem))
                        .build();
        return new ListItem(ContextMenuItemType.CONTEXT_MENU_ITEM_WITH_ICON_BUTTON, model);
    }

    @VisibleForTesting
    ListItem createListItemWithSubmenu(String title, List<ListItem> submenuItems) {
        final PropertyModel model =
                new PropertyModel.Builder(ListMenuSubmenuItemProperties.ALL_KEYS)
                        .with(TITLE, title)
                        .with(ENABLED, true)
                        .with(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER, () -> submenuItems)
                        .build();
        return new ListItem(ListItemType.MENU_ITEM_WITH_SUBMENU, model);
    }

    /**
     * Return the icon and name of the most recently shared app by certain app.
     *
     * @param profile The profile the last shared app was saved to.
     * @param isLink Whether the item is SHARE_LINK.
     */
    private static Pair<@Nullable Drawable, @Nullable CharSequence> createRecentShareAppInfo(
            Profile profile, boolean isLink) {
        return isLink
                ? ShareHelper.getShareableIconAndNameForText(profile)
                // Use jpeg as a generic image type to be shared. Most apps accepting jpeg
                // should also accept other image types.
                : ShareHelper.getShareableIconAndNameForFileContentType(profile, "image/jpeg");
    }

    private String getTitleOrGuessIfNotPresent() {
        String title = mParams.getTitleText();
        if (TextUtils.isEmpty(title)) {
            title = URLUtil.guessFileName(mParams.getSrcUrl().getSpec(), null, null);
        }
        return title;
    }

    /** If not disabled record a UKM for opening the context menu with the lens item. */
    private void maybeRecordUkmLensShown() {
        maybeRecordBooleanUkm("ContextMenuAndroid.Shown", "SearchWithGoogleLens");
    }

    /**
     * Record a boolean UKM if the lens feature is enabled.
     *
     * @param eventName The name of the UKM event to record.
     * @param metricName The name of the UKM metric to record.
     */
    protected void maybeRecordBooleanUkm(String eventName, String metricName) {
        // Disable UKM reporting when incognito.
        if (mItemDelegate.isIncognito()) return;
        WebContents webContents = mItemDelegate.getWebContents();
        if (webContents != null) {
            new UkmRecorder(webContents, eventName).addBooleanMetric(metricName).record();
        }
    }

    private boolean shouldShowSaveImage(boolean isSrcDownloadableScheme) {
        if (!isSrcDownloadableScheme) return false;
        if (mMode == ContextMenuMode.THIN_WEB_VIEW) {
            return mItemDelegate.supportsSaveImage();
        }
        return true;
    }

    /**
     * Check if the search by image is supported.
     *
     * @param isSrcDownloadableScheme Whether the source url has a downloadable scheme.
     * @return True if search by image is supported.
     */
    private boolean checkSupportsGoogleSearchByImage(boolean isSrcDownloadableScheme) {
        final TemplateUrlService templateUrlServiceInstance = getTemplateUrlService();
        return isSrcDownloadableScheme
                && templateUrlServiceInstance.isLoaded()
                && templateUrlServiceInstance.isSearchByImageAvailable()
                && templateUrlServiceInstance.getDefaultSearchEngineTemplateUrl() != null
                && !LocaleManager.getInstance().needToCheckForSearchEnginePromo();
    }

    /** Returns the profile of the current tab via the item delegate. */
    private Profile getProfile() {
        return Profile.fromWebContents(mItemDelegate.getWebContents());
    }

    private boolean enableShareFromContextMenu() {
        return ShareUtils.enableShareForAutomotive(
                mMode == ContextMenuMode.CUSTOM_TAB
                        || mMode == ContextMenuMode.NETWORK_BOUND_TAB
                        || mMode == ContextMenuMode.WEB_APP
                        || mMode == ContextMenuMode.THIN_WEB_VIEW);
    }

    @VisibleForTesting
    void showDownloadRestrictedToast() {
        Toast.makeText(
                        mContext,
                        R.string.download_message_single_download_blocked,
                        Toast.LENGTH_SHORT)
                .show();
    }

    public static int getCustomMenuItemIdStartForTesting() {
        return CUSTOM_MENU_ITEM_ID_START;
    }

    public static String getCustomActionTypeDisplayedHistogramForTesting() {
        return UMA_CONTEXTUAL_CUSTOM_ACTION_TYPE_DISPLAYED;
    }

    public static String getContextualCustomActionTypeSelectedHistogramForTesting() {
        return UMA_CONTEXTUAL_CUSTOM_ACTION_TYPE_SELECTED;
    }

    static void setIsDefaultBrowserForTesting(boolean isDefaultBrowser) {
        sIsDefaultBrowserForTesting = isDefaultBrowser;
        ResettersForTesting.register(() -> sIsDefaultBrowserForTesting = null);
    }

    public void setPendingIntentSenderForTesting(PendingIntentSender sender) {
        mPendingIntentSender = sender;
    }
}
