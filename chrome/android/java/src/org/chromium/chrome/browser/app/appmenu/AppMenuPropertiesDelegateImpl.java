// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.appmenu;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.text.Spannable;
import android.text.SpannableString;
import android.text.style.ForegroundColorSpan;
import android.util.Pair;
import android.util.SparseArray;
import android.view.View;

import androidx.annotation.IntDef;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.content.ContextCompat;
import androidx.core.graphics.drawable.DrawableCompat;

import com.google.common.primitives.UnsignedLongs;

import org.chromium.base.CallbackController;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.Contract;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.accessibility.PageZoomMenuItemViewBinder;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.PowerBookmarkUtils;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.multiwindow.MultiWindowModeStateDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.night_mode.WebContentsDarkModeController;
import org.chromium.chrome.browser.offlinepages.OfflinePageUtils;
import org.chromium.chrome.browser.open_in_app.OpenInAppMenuItemProvider;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.readaloud.ReadAloudController;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntry;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedWindow;
import org.chromium.chrome.browser.recent_tabs.SessionRecentlyClosedEntry;
import org.chromium.chrome.browser.share.ShareHelper;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.GroupWindowChecker;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupUiUtils;
import org.chromium.chrome.browser.toolbar.ToolbarManager;
import org.chromium.chrome.browser.translate.TranslateUtils;
import org.chromium.chrome.browser.ui.appmenu.AppMenuBookmarkItemProperties;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler.AppMenuItemType;
import org.chromium.chrome.browser.ui.appmenu.AppMenuItemProperties;
import org.chromium.chrome.browser.ui.appmenu.AppMenuPropertiesDelegate;
import org.chromium.chrome.browser.ui.appmenu.AppMenuRecentEntryItemProperties;
import org.chromium.chrome.browser.ui.appmenu.AppMenuTabGroupItemProperties;
import org.chromium.chrome.browser.ui.appmenu.AppMenuTabItemProperties;
import org.chromium.chrome.browser.ui.bottombar.BottomBarConfigUtils;
import org.chromium.chrome.browser.ui.extensions.ExtensionUi;
import org.chromium.chrome.browser.util.BrowserUiUtils;
import org.chromium.chrome.browser.util.BrowserUiUtils.ModuleTypeOnStartAndNtp;
import org.chromium.chrome.browser.webapps.WebappRegistry;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.accessibility.PageZoomManager;
import org.chromium.components.browser_ui.accessibility.PageZoomMenuItemCoordinator;
import org.chromium.components.browser_ui.accessibility.PageZoomProperties;
import org.chromium.components.browser_ui.accessibility.PageZoomUtils;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceSubscription;
import org.chromium.components.commerce.core.IdentifierType;
import org.chromium.components.commerce.core.ManagementType;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.commerce.core.SubscriptionType;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.web_distiller.core.WebDistillerUrlUtils;
import org.chromium.components.webapps.WebappsUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.LayoutViewBuilder;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.ModelListAdapter;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.function.BiFunction;

/**
 * Base implementation of {@link AppMenuPropertiesDelegate} that handles hiding and showing menu
 * items based on activity state.
 */
@NullMarked
public abstract class AppMenuPropertiesDelegateImpl implements AppMenuPropertiesDelegate {
    public static final String BOOKMARK_ID_BUNDLE_KEY = "BookmarkId";
    public static final String TAB_ID_BUNDLE_KEY = "TabId";
    public static final String TAB_URL_BUNDLE_KEY = "TabUrl";
    public static final String TAB_GROUP_ID_BUNDLE_KEY = "TabGroupId";
    public static final String SYNC_GROUP_ID_BUNDLE_KEY = "SyncGroupId";
    public static final String RECENT_ENTRY_SESSION_ID_BUNDLE_KEY = "RecentEntrySessionId";
    public static final String RECENT_ENTRY_INSTANCE_ID_BUNDLE_KEY = "RecentEntryInstanceId";
    public static final String RECENT_ENTRY_SESSION_TAG_BUNDLE_KEY = "RecentEntrySessionTag";
    public static final String RECENT_ENTRY_TAB_ID_BUNDLE_KEY = "RecentEntryTabId";

    private static @Nullable Boolean sItemBookmarkedForTesting;

    protected final Context mContext;
    protected final boolean mIsTablet;
    protected final ActivityTabProvider mActivityTabProvider;
    protected final MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    protected final TabModelSelector mTabModelSelector;
    protected final ToolbarManager mToolbarManager;
    protected final View mDecorView;
    protected final MonotonicObservableSupplier<ReadAloudController> mReadAloudControllerSupplier;
    protected final @Nullable PageZoomManager mPageZoomManager;
    protected final @Nullable PageZoomMenuItemCoordinator mPageZoomMenuItemCoordinator;

    private CallbackController mCallbackController = new CallbackController();
    protected final NullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier;
    private @Nullable ModelList mModelList;
    private int mReadAloudPos;
    protected @Nullable Runnable mReadAloudAppMenuResetter;
    private boolean mHasReadAloudInserted;
    protected final @Nullable OpenInAppMenuItemProvider mOpenInAppMenuItemProvider;
    private final AppMenuItemTheme mAppMenuItemTheme;

    @VisibleForTesting
    @IntDef({
        MenuGroup.INVALID,
        MenuGroup.PAGE_MENU,
        MenuGroup.OVERVIEW_MODE_MENU,
        MenuGroup.TABLET_EMPTY_MODE_MENU
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface MenuGroup {
        int INVALID = -1;
        int PAGE_MENU = 0;
        int OVERVIEW_MODE_MENU = 1;
        int TABLET_EMPTY_MODE_MENU = 2;
    }

    @IntDef({CustomMenuItemType.ZOOM_ITEM})
    @Retention(RetentionPolicy.SOURCE)
    public @interface CustomMenuItemType {
        int ZOOM_ITEM = AppMenuItemType.NUM_ENTRIES;
    }

    private @Nullable LayoutStateProvider mLayoutStateProvider;

    /**
     * Construct a new {@link AppMenuPropertiesDelegateImpl}.
     *
     * @param context The activity context.
     * @param activityTabProvider The {@link ActivityTabProvider} for the containing activity.
     * @param multiWindowModeStateDispatcher The {@link MultiWindowModeStateDispatcher} for the
     *     containing activity.
     * @param tabModelSelector The {@link TabModelSelector} for the containing activity.
     * @param toolbarManager The {@link ToolbarManager} for the containing activity.
     * @param decorView The decor {@link View}, e.g. from Window#getDecorView(), for the containing
     *     activity.
     * @param layoutStateProvidersSupplier An {@link MonotonicObservableSupplier} for the {@link
     *     LayoutStateProvider} associated with the containing activity.
     * @param bookmarkModelSupplier An {@link MonotonicObservableSupplier} for the {@link
     *     BookmarkModel}.
     * @param pageZoomManager The {@link PageZoomManager} used to manage the page zoom.
     * @param openInAppMenuItemProvider The {@link OpenInAppMenuItemProvider} that may provide an
     *     open in app item.
     */
    protected AppMenuPropertiesDelegateImpl(
            Context context,
            ActivityTabProvider activityTabProvider,
            MultiWindowModeStateDispatcher multiWindowModeStateDispatcher,
            TabModelSelector tabModelSelector,
            ToolbarManager toolbarManager,
            View decorView,
            @Nullable OneshotSupplier<LayoutStateProvider> layoutStateProvidersSupplier,
            NullableObservableSupplier<BookmarkModel> bookmarkModelSupplier,
            MonotonicObservableSupplier<ReadAloudController> readAloudControllerSupplier,
            @Nullable PageZoomManager pageZoomManager,
            @Nullable OpenInAppMenuItemProvider openInAppMenuItemProvider) {
        mContext = context;
        mIsTablet = DeviceFormFactor.isNonMultiDisplayContextOnTablet(mContext);
        mActivityTabProvider = activityTabProvider;
        mMultiWindowModeStateDispatcher = multiWindowModeStateDispatcher;
        mTabModelSelector = tabModelSelector;
        mToolbarManager = toolbarManager;
        mDecorView = decorView;
        mReadAloudControllerSupplier = readAloudControllerSupplier;

        if (layoutStateProvidersSupplier != null) {
            layoutStateProvidersSupplier.onAvailable(
                    mCallbackController.makeCancelable(
                            (LayoutStateProvider layoutStateProvider) ->
                                    mLayoutStateProvider = layoutStateProvider));
        }

        mBookmarkModelSupplier = bookmarkModelSupplier;
        mPageZoomManager = pageZoomManager;
        mPageZoomMenuItemCoordinator =
                pageZoomManager != null ? new PageZoomMenuItemCoordinator(pageZoomManager) : null;
        mOpenInAppMenuItemProvider = openInAppMenuItemProvider;
        mAppMenuItemTheme = new AppMenuItemTheme(mContext, mTabModelSelector);
    }

    protected AppMenuItemTheme getAppMenuItemTheme() {
        return mAppMenuItemTheme;
    }

    @SuppressWarnings("NullAway")
    @Override
    public void destroy() {
        if (mCallbackController != null) {
            mCallbackController.destroy();
            mCallbackController = null;
        }
        ReadAloudController readAloudController = mReadAloudControllerSupplier.get();
        if (readAloudController != null) {
            readAloudController.removeReadabilityUpdateListener(mReadAloudAppMenuResetter);
        }
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public @Nullable Runnable getReadAloudmenuResetter() {
        return mReadAloudAppMenuResetter;
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    public @Nullable ModelList getModelList() {
        return mModelList;
    }

    /**
     * @return Whether the app menu for a web page should be shown.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    public boolean shouldShowPageMenu() {
        boolean isInHub = isInHub();
        if (mIsTablet) {
            boolean hasTabs = mTabModelSelector.getCurrentModel().getCount() != 0;
            return hasTabs && !isInHub;
        } else {
            return !isInHub;
        }
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    @MenuGroup
    public int getMenuGroup() {
        // Determine which menu to show.
        @MenuGroup int menuGroup = MenuGroup.INVALID;
        if (shouldShowPageMenu()) menuGroup = MenuGroup.PAGE_MENU;

        boolean isInHub = isInHub();
        if (mIsTablet) {
            boolean hasTabs = mTabModelSelector.getCurrentModel().getCount() != 0;
            if (hasTabs && isInHub) {
                menuGroup = MenuGroup.OVERVIEW_MODE_MENU;
            } else if (!hasTabs) {
                menuGroup = MenuGroup.TABLET_EMPTY_MODE_MENU;
            }
        } else if (isInHub) {
            menuGroup = MenuGroup.OVERVIEW_MODE_MENU;
        }
        assert menuGroup != MenuGroup.INVALID;
        return menuGroup;
    }

    /**
     * @return Whether the Hub is showing.
     */
    private boolean isInHub() {
        return mLayoutStateProvider != null
                && mLayoutStateProvider.isLayoutVisible(LayoutType.HUB)
                && !mLayoutStateProvider.isLayoutStartingToHide(LayoutType.HUB);
    }

    @Override
    public final ModelList getMenuItems() {
        mReadAloudPos = -1;
        mHasReadAloudInserted = false;
        mModelList = buildMenuModelList();
        return mModelList;
    }

    /** Construct the ModelList for the appropriate current state of the menu. */
    @VisibleForTesting
    public abstract ModelList buildMenuModelList();

    /**
     * @param currentTab The currentTab for which the app menu is showing.
     * @return Whether reader mode is currently showing.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    @Contract("null -> false")
    public boolean isReaderModeShowing(@Nullable Tab currentTab) {
        return currentTab != null && WebDistillerUrlUtils.isDistilledPage(currentTab.getUrl());
    }

    /** Construct the reader mode menu item. */
    protected MVCListAdapter.ListItem buildReaderModeItem(Tab currentTab, boolean showIcon) {
        return AppMenuItemUtils.createStandardListItem(
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.reader_mode_menu_id,
                        WebDistillerUrlUtils.isDistilledPage(currentTab.getUrl())
                                ? R.string.hide_reading_mode_text
                                : R.string.show_reading_mode_text,
                        showIcon ? R.drawable.ic_mobile_friendly_24dp : 0,
                        isMenuIconAtStart()),
                showIcon);
    }

    /**
     * @param currentTab The currentTab for which the app menu is showing.
     * @return Whether the {@code currentTab} may be downloaded, indicating whether the download
     *     page menu item should be enabled.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    @Contract("null -> false")
    public boolean shouldEnableDownloadPage(@Nullable Tab currentTab) {
        return OfflinePageUtils.isAllowedToDownloadPage(currentTab);
    }

    /**
     * @param currentTab The currentTab for which the app menu is showing.
     * @return Whether bookmark page menu item should be checked, indicating that the current tab is
     *     bookmarked.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    public boolean shouldCheckBookmarkStar(Tab currentTab) {
        if (sItemBookmarkedForTesting != null) return sItemBookmarkedForTesting;

        var bookmarkModel = mBookmarkModelSupplier.get();
        if (bookmarkModel == null) return false;
        return bookmarkModel.hasBookmarkIdForTab(currentTab);
    }

    @VisibleForTesting
    public boolean isMultiInstanceEnabled() {
        return MultiWindowUtils.isMultiInstanceApi31Enabled();
    }

    @VisibleForTesting
    public boolean isTabletSizeScreen() {
        return mIsTablet;
    }

    /**
     * @param currentTab The currentTab for which the app menu is showing.
     * @return Whether the currentTab should show an app menu item that requires a webContents. This
     *     will return false for native NTP, and true otherwise.
     */
    protected boolean shouldShowWebContentsDependentMenuItem(Tab currentTab) {
        return !currentTab.isNativePage() && currentTab.getWebContents() != null;
    }

    /**
     * This method should only be called once per context menu shown.
     *
     * @param currentTab The currentTab for which the app menu is showing.
     * @return Whether the translate menu item should be displayed.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    @Contract("null -> false")
    public boolean shouldShowTranslateMenuItem(@Nullable Tab currentTab) {
        return currentTab != null && TranslateUtils.canTranslateCurrentTab(currentTab, true);
    }

    /** Construct the translate menu item for the given tab. */
    protected ListItem buildTranslateMenuItem(Tab currentTab, boolean showIcon) {
        assert shouldShowTranslateMenuItem(currentTab);
        return new MVCListAdapter.ListItem(
                AppMenuHandler.AppMenuItemType.STANDARD,
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.translate_id,
                        R.string.menu_translate,
                        showIcon ? R.drawable.ic_translate : 0,
                        isMenuIconAtStart()));
    }

    /** Return whether the current tab should show the "Open with..." item. */
    @Contract("null -> false")
    protected boolean shouldShowOpenWithItem(@Nullable Tab currentTab) {
        return currentTab != null
                && currentTab.isNativePage()
                && assumeNonNull(currentTab.getNativePage()).isPdf();
    }

    /** Construct the "Open with..." item for the given tab. */
    protected ListItem buildOpenWithItem(Tab currentTab, boolean showIcon) {
        assert shouldShowOpenWithItem(currentTab);
        return new MVCListAdapter.ListItem(
                AppMenuHandler.AppMenuItemType.STANDARD,
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.open_with_id,
                        R.string.menu_open_with,
                        showIcon ? R.drawable.ic_open_in_new : 0,
                        isMenuIconAtStart()));
    }

    /**
     * @param isNativePage Whether the current tab is a native page.
     * @param isFileScheme Whether URL for the current tab starts with the file:// scheme.
     * @param isContentScheme Whether URL for the current tab starts with the file:// scheme.
     * @param isIncognito Whether the current tab is incognito.
     * @param url The URL for the current tab.
     * @return Whether the homescreen menu item should be displayed.
     */
    protected boolean shouldShowHomeScreenMenuItem(
            boolean isNativePage,
            boolean isFileScheme,
            boolean isContentScheme,
            boolean isIncognito,
            GURL url) {
        // Hide 'Add to homescreen' for the following:
        // * native pages - Android doesn't know how to direct those URLs.
        // * incognito pages - To avoid problems where users create shortcuts in incognito
        //                      mode and then open the webapp in regular mode.
        // * file:// - After API 24, file: URIs are not supported in VIEW intents and thus
        //             can not be added to the homescreen.
        // * content:// - Accessing external content URIs requires the calling app to grant
        //                access to the resource via FLAG_GRANT_READ_URI_PERMISSION, and that
        //                is not persisted when adding to the homescreen.
        // * If creating shortcuts it not supported by the current home screen.
        return WebappsUtils.isAddToHomeIntentSupported()
                && !isNativePage
                && !isFileScheme
                && !isContentScheme
                && !isIncognito
                && !url.isEmpty();
    }

    /**
     * Returns whether the "Download page" menu item should be displayed.
     *
     * @param currentTab Current tab being displayed.
     */
    @Contract("null -> false")
    protected boolean shouldShowDownloadPageMenuItem(@Nullable Tab currentTab) {
        return isTabletSizeScreen() && shouldEnableDownloadPage(currentTab);
    }

    /** Build the PropertyModel for the backward navigation action. */
    protected PropertyModel buildBackwardActionModel(@Nullable Tab currentTab) {
        PropertyModel backwardButton =
                AppMenuItemUtils.buildModelForIcon(
                        mContext,
                        R.id.back_menu_id,
                        R.string.accessibility_menu_back,
                        R.string.menu_back,
                        R.drawable.btn_back);
        backwardButton.set(
                AppMenuItemProperties.ENABLED, currentTab != null && currentTab.canGoBack());
        return backwardButton;
    }

    /** Build the PropertyModel for the forward navigation action. */
    protected PropertyModel buildForwardActionModel(@Nullable Tab currentTab) {
        PropertyModel forwardButton =
                AppMenuItemUtils.buildModelForIcon(
                        mContext,
                        R.id.forward_menu_id,
                        R.string.accessibility_menu_forward,
                        R.string.menu_forward,
                        R.drawable.btn_forward);
        forwardButton.set(
                AppMenuItemProperties.ENABLED, currentTab != null && currentTab.canGoForward());
        return forwardButton;
    }

    /** Build the PropertyModel for the bookmark this page action. */
    protected PropertyModel buildBookmarkActionModel(@Nullable Tab currentTab) {
        PropertyModel bookmarkButton =
                AppMenuItemUtils.buildModelForIcon(
                        mContext,
                        R.id.bookmark_this_page_id,
                        R.string.accessibility_menu_bookmark,
                        R.string.menu_bookmark,
                        0);
        updateBookmarkMenuItemShortcut(bookmarkButton, currentTab);
        return bookmarkButton;
    }

    /** Build the PropertyModel for the download this page action. */
    protected PropertyModel buildDownloadActionModel(@Nullable Tab currentTab) {
        int titleId = DeviceInfo.isDesktop() ? R.string.menu_save_page_as : R.string.download_page;
        PropertyModel downloadButton =
                AppMenuItemUtils.buildModelForIcon(
                        mContext,
                        R.id.offline_page_id,
                        titleId,
                        R.string.menu_download,
                        R.drawable.ic_file_download_white_24dp);
        downloadButton.set(AppMenuItemProperties.ENABLED, shouldEnableDownloadPage(currentTab));
        return downloadButton;
    }

    protected boolean shouldShowPageInfoItem() {
        Tab currentTab = mActivityTabProvider.get();
        if (currentTab != null && UrlUtilities.isNtpUrl(currentTab.getUrl())) {
            return false;
        }
        return BrowserUiUtils.isPageInfoMovedToAppMenu(mContext)
                || ChromeFeatures.ThreeDotMenuBackButton.isEnabled();
    }

    /** Construct the page info menu item. */
    protected MVCListAdapter.ListItem buildPageInfoItem(
            @Nullable Tab currentTab, boolean showIcon) {
        MVCListAdapter.ListItem item =
                AppMenuItemUtils.createStandardListItem(
                        AppMenuItemUtils.buildModelForStandardMenuItem(
                                mContext,
                                mAppMenuItemTheme,
                                R.id.info_menu_id,
                                R.string.menu_site_controls,
                                showIcon ? R.drawable.ic_settings_tune_24dp : 0,
                                isMenuIconAtStart()),
                        showIcon);
        item.model.set(AppMenuItemProperties.ENABLED, currentTab != null);
        return item;
    }

    /** Build the PropertyModel for the page info action. */
    protected PropertyModel buildPageInfoModel(@Nullable Tab currentTab) {
        PropertyModel pageInfoButton =
                AppMenuItemUtils.buildModelForIcon(
                        mContext,
                        R.id.info_menu_id,
                        R.string.accessibility_menu_info,
                        R.string.menu_page_info,
                        R.drawable.btn_info);
        pageInfoButton.set(AppMenuItemProperties.ENABLED, currentTab != null);
        return pageInfoButton;
    }

    protected ListItem buildExtensionsParentItem() {
        assert shouldShowExtensionsItem();

        List<ListItem> submenuItems = new ArrayList<>();
        submenuItems.add(buildExtensionsMenuItem(/* showIcon= */ false));
        submenuItems.add(buildManageExtensionsItem());
        submenuItems.add(buildChromeWebstoreItem());

        return new ListItem(
                shouldShowIconBeforeItem()
                        ? AppMenuHandler.AppMenuItemType.MENU_ITEM_WITH_SUBMENU
                        : AppMenuHandler.AppMenuItemType.MENU_ITEM_WITH_SUBMENU_NO_ICON,
                AppMenuItemUtils.buildModelForMenuItemWithSubmenu(
                        mContext,
                        getAppMenuItemTheme(),
                        R.id.extensions_parent_menu_id,
                        R.string.menu_extensions,
                        shouldShowIconBeforeItem()
                                ? R.drawable.ic_extension_24dp
                                : Resources.ID_NULL,
                        () -> submenuItems,
                        isMenuIconAtStart()));
    }

    protected ListItem buildExtensionsMenuItem(boolean showIcon) {
        assert shouldShowExtensionsItem();

        return AppMenuItemUtils.createStandardListItem(
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        getAppMenuItemTheme(),
                        R.id.extensions_menu_menu_id,
                        R.string.menu_extensions_menu,
                        showIcon ? R.drawable.ic_extension_24dp : Resources.ID_NULL,
                        isMenuIconAtStart()),
                showIcon);
    }

    private ListItem buildManageExtensionsItem() {
        assert shouldShowExtensionsItem();

        // The id {@code R.id.extensions_menu_id} is used for both when this flag is enabled and
        // disabled but in different context.
        assert isSubmenusEnabled(mContext);

        return AppMenuItemUtils.createStandardListItem(
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        getAppMenuItemTheme(),
                        R.id.manage_extensions_menu_id,
                        R.string.menu_manage_extensions,
                        Resources.ID_NULL,
                        isMenuIconAtStart()),
                /* showIcon= */ false);
    }

    private ListItem buildChromeWebstoreItem() {
        assert shouldShowExtensionsItem();
        return AppMenuItemUtils.createStandardListItem(
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        getAppMenuItemTheme(),
                        R.id.extensions_webstore_menu_id,
                        R.string.menu_chrome_webstore,
                        Resources.ID_NULL,
                        isMenuIconAtStart()),
                /* showIcon= */ false);
    }

    /** Build the PropertyModel for the reload/stop action. */
    protected PropertyModel buildReloadModel(@Nullable Tab currentTab) {
        PropertyModel reloadButton =
                AppMenuItemUtils.buildModelForIcon(
                        mContext,
                        R.id.reload_menu_id,
                        R.string.accessibility_btn_refresh,
                        R.string.refresh,
                        0);
        Drawable icon =
                assumeNonNull(AppCompatResources.getDrawable(mContext, R.drawable.btn_reload_stop));
        icon = icon.mutate();
        DrawableCompat.setTintList(
                icon, mContext.getColorStateList(R.color.default_icon_color_tint_list));
        reloadButton.set(AppMenuItemProperties.ICON, icon);
        reloadButton.set(AppMenuItemProperties.ENABLED, currentTab != null);
        if (currentTab != null) updateReloadPropertyModel(reloadButton, currentTab.isLoading());
        return reloadButton;
    }

    /**
     * Builds the appropriate item for adding the current page to the homescreen of the device.
     *
     * @param currentTab The currently selected Tab.
     * @param showIcon Whether the icon should be shown for this item.
     * @return The add to homescreen list item.
     */
    protected ListItem buildAddToHomescreenListItem(Tab currentTab, boolean showIcon) {
        String manifestId = WebappRegistry.getManifestIdOrUrl(currentTab);

        PropertyModel model =
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.universal_install,
                        R.string.menu_install_create_shortcut,
                        showIcon ? R.drawable.ic_add_to_home_screen : 0,
                        isMenuIconAtStart());

        boolean isPending = WebappRegistry.getInstance().isWebApkPending(manifestId);
        if (isPending) {
            model.set(AppMenuItemProperties.ICON_COLOR_RES, R.color.default_icon_color_disabled);

            String titleText = mContext.getString(R.string.menu_install_create_shortcut);
            SpannableString spannableTitle = new SpannableString(titleText);
            spannableTitle.setSpan(
                    new ForegroundColorSpan(
                            mContext.getColor(R.color.default_text_color_disabled_list)),
                    0,
                    titleText.length(),
                    Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
            model.set(AppMenuItemProperties.TITLE, spannableTitle);
        }

        return new ListItem(
                showIcon
                        ? AppMenuHandler.AppMenuItemType.STANDARD
                        : AppMenuHandler.AppMenuItemType.STANDARD_NO_ICON,
                model);
    }

    private static @Nullable Bundle getTabGroupBundleForMenuItem(PropertyModel model) {
        TabGroupId tabGroupId =
                model.containsKey(AppMenuTabGroupItemProperties.TAB_GROUP_ID)
                        ? model.get(AppMenuTabGroupItemProperties.TAB_GROUP_ID)
                        : null;
        String syncGroupId =
                model.containsKey(AppMenuTabGroupItemProperties.SYNC_GROUP_ID)
                        ? model.get(AppMenuTabGroupItemProperties.SYNC_GROUP_ID)
                        : null;
        if (tabGroupId == null && syncGroupId == null) {
            return null;
        }
        Bundle bundle = new Bundle();
        if (tabGroupId != null) {
            bundle.putBundle(TAB_GROUP_ID_BUNDLE_KEY, tabGroupId.getToken().toBundle());
        }
        if (syncGroupId != null) {
            bundle.putString(SYNC_GROUP_ID_BUNDLE_KEY, syncGroupId);
        }
        return bundle;
    }

    @Override
    public @Nullable Bundle getBundleForMenuItem(PropertyModel model) {
        if (model.containsKey(AppMenuBookmarkItemProperties.BOOKMARK_ID)) {
            BookmarkId bookmarkId = model.get(AppMenuBookmarkItemProperties.BOOKMARK_ID);
            assert bookmarkId != null;

            Bundle bundle = new Bundle();
            bundle.putString(
                    AppMenuPropertiesDelegateImpl.BOOKMARK_ID_BUNDLE_KEY, bookmarkId.toString());
            return bundle;
        }
        Bundle tabGroupBundle = getTabGroupBundleForMenuItem(model);
        if (tabGroupBundle != null) {
            return tabGroupBundle;
        }
        if (model.containsKey(AppMenuTabItemProperties.TAB_ID)) {
            Bundle bundle = new Bundle();
            bundle.putInt(TAB_ID_BUNDLE_KEY, model.get(AppMenuTabItemProperties.TAB_ID));
            GURL tabUrl = model.get(AppMenuTabItemProperties.TAB_URL);
            if (tabUrl != null && tabUrl.isValid()) {
                bundle.putString(TAB_URL_BUNDLE_KEY, tabUrl.getSpec());
            }
            return bundle;
        }
        if (model.containsKey(AppMenuRecentEntryItemProperties.FOREIGN_SESSION_TAB)
                && model.get(AppMenuRecentEntryItemProperties.FOREIGN_SESSION_TAB) != null) {
            ForeignSessionTab tab =
                    (ForeignSessionTab)
                            model.get(AppMenuRecentEntryItemProperties.FOREIGN_SESSION_TAB);
            assert tab != null;

            String sessionTag = model.get(AppMenuRecentEntryItemProperties.FOREIGN_SESSION_TAG);
            assert sessionTag != null;

            Bundle bundle = new Bundle();
            bundle.putString(RECENT_ENTRY_SESSION_TAG_BUNDLE_KEY, sessionTag);
            bundle.putInt(RECENT_ENTRY_TAB_ID_BUNDLE_KEY, tab.id);
            return bundle;
        }
        if (model.containsKey(AppMenuRecentEntryItemProperties.RECENT_ENTRY)
                && model.get(AppMenuRecentEntryItemProperties.RECENT_ENTRY) != null) {
            RecentlyClosedEntry entry =
                    (RecentlyClosedEntry) model.get(AppMenuRecentEntryItemProperties.RECENT_ENTRY);
            assert entry != null;
            Bundle bundle = new Bundle();
            if (entry instanceof SessionRecentlyClosedEntry sessionEntry) {
                bundle.putInt(RECENT_ENTRY_SESSION_ID_BUNDLE_KEY, sessionEntry.getSessionId());
                if (model.containsKey(AppMenuRecentEntryItemProperties.WINDOW_ID)) {
                    bundle.putInt(
                            RECENT_ENTRY_INSTANCE_ID_BUNDLE_KEY,
                            model.get(AppMenuRecentEntryItemProperties.WINDOW_ID));
                }
            } else if (entry instanceof RecentlyClosedWindow window) {
                bundle.putInt(RECENT_ENTRY_INSTANCE_ID_BUNDLE_KEY, window.getInstanceId());
            } else {
                assert false;
            }
            return bundle;
        }
        return null;
    }

    private void observeReadabilityUpdates(@Nullable Tab currentTab) {
        ReadAloudController readAloudController = mReadAloudControllerSupplier.get();
        if (readAloudController == null) return;

        if (mReadAloudAppMenuResetter == null) {
            mReadAloudAppMenuResetter =
                    () -> {
                        boolean isReadable = isTabReadable(currentTab);
                        if (isReadable) {
                            assumeNonNull(mModelList);
                            maybeInsertReadAloudItem(mModelList);
                        } else {
                            maybeFindAndRemoveReadAloudItem();
                        }
                    };
        }
        readAloudController.addReadabilityUpdateListener(mReadAloudAppMenuResetter);
    }

    private boolean isTabReadable(@Nullable Tab tab) {
        ReadAloudController readAloudController = mReadAloudControllerSupplier.get();
        return tab != null && readAloudController != null && readAloudController.isReadable(tab);
    }

    /**
     * Observes the state of readability for the current tab and adds the read aloud item if
     * appropriate.
     *
     * @param modelList The list where the read aloud option should be added if conditions allow.
     * @param currentTab The currently selected tab.
     */
    protected void observeAndMaybeAddReadAloud(ModelList modelList, @Nullable Tab currentTab) {
        mReadAloudPos = modelList.size();
        observeReadabilityUpdates(currentTab);
        if (isTabReadable(currentTab)) {
            maybeInsertReadAloudItem(modelList);
        }
    }

    /**
     * Try finding ReadAloud in the mModelList (being in the model means it was visible in the app
     * menu). If found, remove it from the model, and update the last position on the read aloud
     * item in the menu.
     */
    private void maybeFindAndRemoveReadAloudItem() {
        if (mModelList == null) {
            return;
        }
        Iterator<ListItem> it = mModelList.iterator();
        int counter = 0;
        while (it.hasNext()) {
            ListItem li = it.next();
            int id = li.model.get(AppMenuItemProperties.MENU_ITEM_ID);
            if (id == R.id.readaloud_menu_id) {
                mReadAloudPos = counter;
                mModelList.remove(li);
                mHasReadAloudInserted = false;
                return;
            }
            counter++;
        }
    }

    /** If ReadAloud is not present in modelList, insert it at the saved position. */
    private void maybeInsertReadAloudItem(ModelList modelList) {
        // Already on the list, return early
        if (mHasReadAloudInserted) {
            return;
        }

        // now try to insert it.
        assert mReadAloudPos != -1 : "Unexpectedly missing position for the read aloud menu item";
        if (mReadAloudPos != -1) {
            mHasReadAloudInserted = true;
            PropertyModel propertyModel =
                    AppMenuItemUtils.buildModelForStandardMenuItem(
                            mContext,
                            mAppMenuItemTheme,
                            R.id.readaloud_menu_id,
                            R.string.menu_listen_to_this_page,
                            R.drawable.ic_play_circle,
                            isMenuIconAtStart());
            modelList.add(
                    mReadAloudPos,
                    new MVCListAdapter.ListItem(AppMenuItemType.STANDARD, propertyModel));
        }
    }

    @Override
    public void loadingStateChanged(boolean isLoading) {
        if (mModelList == null) return;

        for (ListItem listItem : mModelList) {
            if (listItem.model.get(AppMenuItemProperties.MENU_ITEM_ID) == R.id.icon_row_menu_id) {
                ModelList subList = listItem.model.get(AppMenuItemProperties.ADDITIONAL_ICONS);
                for (ListItem subListItem : subList) {
                    if (subListItem.model.get(AppMenuItemProperties.MENU_ITEM_ID)
                            == R.id.reload_menu_id) {
                        updateReloadPropertyModel(subListItem.model, isLoading);

                        // The additional icons model list is not observed, so replace the full
                        // list object to trigger an update.
                        ModelList replacementList = new ModelList();
                        replacementList.addAll(subList);
                        listItem.model.set(AppMenuItemProperties.ADDITIONAL_ICONS, replacementList);
                        return;
                    }
                }
            }
        }
    }

    /**
     * Updates the given model based on the current loading state of the tab.
     *
     * @param reloadPropertyModel The property model associated with the reload action.
     * @param isLoading Whether the current tab is loading or not.
     */
    protected void updateReloadPropertyModel(PropertyModel reloadPropertyModel, boolean isLoading) {
        Resources resources = mContext.getResources();
        reloadPropertyModel
                .get(AppMenuItemProperties.ICON)
                .setLevel(
                        isLoading
                                ? resources.getInteger(R.integer.reload_button_level_stop)
                                : resources.getInteger(R.integer.reload_button_level_reload));
        reloadPropertyModel.set(
                AppMenuItemProperties.TITLE,
                resources.getString(
                        isLoading
                                ? R.string.accessibility_btn_stop_loading
                                : R.string.accessibility_btn_refresh));
        reloadPropertyModel.set(
                AppMenuItemProperties.TITLE_CONDENSED,
                resources.getString(isLoading ? R.string.menu_stop_refresh : R.string.refresh));
    }

    @Override
    public void onMenuDismissed() {}

    @Override
    public @Nullable View buildFooterView(AppMenuHandler appMenuHandler) {
        return null;
    }

    @Override
    public @Nullable View buildHeaderView() {
        return null;
    }

    @Override
    public boolean shouldShowIconBeforeItem() {
        return false;
    }

    @Override
    public boolean isMenuIconAtStart() {
        return false;
    }

    @Override
    public boolean shouldShowIconRow() {
        return false;
    }

    @Override
    public boolean shouldKeepMenuBelowTopControls() {
        return !BottomBarConfigUtils.isNtp(mActivityTabProvider.get());
    }

    /**
     * Updates the bookmark item's visibility.
     *
     * @param bookmarkMenuModel The {@link PropertyModel} associated with the bookmark item being
     *     updated.
     * @param currentTab Current tab being displayed.
     */
    protected void updateBookmarkMenuItemShortcut(
            PropertyModel bookmarkMenuModel, @Nullable Tab currentTab) {
        var bookmarkModel = mBookmarkModelSupplier.get();
        if (bookmarkModel == null || currentTab == null) {
            // If the BookmarkModel still isn't available, assume the bookmark menu item is not
            // editable.
            bookmarkMenuModel.set(AppMenuItemProperties.ENABLED, false);
        } else {
            bookmarkMenuModel.set(
                    AppMenuItemProperties.ENABLED, bookmarkModel.isEditBookmarksEnabled());
        }

        if (currentTab != null && shouldCheckBookmarkStar(currentTab)) {
            bookmarkMenuModel.set(
                    AppMenuItemProperties.ICON,
                    AppCompatResources.getDrawable(mContext, R.drawable.ic_star_filled_24dp));
            bookmarkMenuModel.set(AppMenuItemProperties.CHECKED, true);
            bookmarkMenuModel.set(
                    AppMenuItemProperties.TITLE_CONDENSED,
                    mContext.getString(R.string.edit_bookmark));
        } else {
            bookmarkMenuModel.set(
                    AppMenuItemProperties.ICON,
                    AppCompatResources.getDrawable(mContext, R.drawable.ic_star_24dp));
            bookmarkMenuModel.set(AppMenuItemProperties.CHECKED, false);
            bookmarkMenuModel.set(
                    AppMenuItemProperties.TITLE_CONDENSED,
                    mContext.getString(R.string.menu_bookmark));
        }
    }

    /**
     * Builds the appropriate price tracking menu item for the current tab (if any).
     *
     * @param currentTab The currently selected tab.
     * @param showIcon Whether icons should be shown for this menu item.
     * @return The price tracking item appropriate for the current conditions (if any).
     */
    protected @Nullable ListItem maybeBuildPriceTrackingListItem(
            @Nullable Tab currentTab, boolean showIcon) {
        Boolean show = getPriceTrackingMenuItemInfo(currentTab);
        if (show == null) return null;

        if (show) {
            return new ListItem(
                    AppMenuItemType.STANDARD,
                    AppMenuItemUtils.buildModelForStandardMenuItem(
                            mContext,
                            mAppMenuItemTheme,
                            R.id.enable_price_tracking_menu_id,
                            R.string.enable_price_tracking_menu_item,
                            showIcon ? R.drawable.price_tracking_disabled : 0,
                            isMenuIconAtStart()));
        } else {
            return new ListItem(
                    AppMenuItemType.STANDARD,
                    AppMenuItemUtils.buildModelForStandardMenuItem(
                            mContext,
                            mAppMenuItemTheme,
                            R.id.disable_price_tracking_menu_id,
                            R.string.disable_price_tracking_menu_item,
                            showIcon ? R.drawable.price_tracking_enabled_filled : 0,
                            isMenuIconAtStart()));
        }
    }

    /**
     * Determine which menu to show for price tracking feature.
     *
     * @param currentTab The currently selected tab.
     * @return {@code true} to show 'enable'. Shows no option if {@code null}.
     */
    public @Nullable Boolean getPriceTrackingMenuItemInfo(@Nullable Tab currentTab) {
        if (currentTab == null || currentTab.getWebContents() == null) {
            return null;
        }

        Profile profile = currentTab.getProfile();
        ShoppingService service = ShoppingServiceFactory.getForProfile(profile);
        ShoppingService.ProductInfo info = null;
        if (service != null) {
            info = service.getAvailableProductInfoForUrl(currentTab.getUrl());
        }

        // If price tracking isn't enabled or the page isn't eligible, then hide both items.
        if (!CommerceFeatureUtils.isShoppingListEligible(service)
                || !PowerBookmarkUtils.isPriceTrackingEligible(currentTab)
                || mBookmarkModelSupplier.get() == null) {
            return null;
        }

        boolean showStartPriceTracking = true;
        if (info != null && info.productClusterId != null) {
            CommerceSubscription sub =
                    new CommerceSubscription(
                            SubscriptionType.PRICE_TRACK,
                            IdentifierType.PRODUCT_CLUSTER_ID,
                            UnsignedLongs.toString(info.productClusterId),
                            ManagementType.USER_MANAGED,
                            null);
            boolean isSubscribed = service.isSubscribedFromCache(sub);
            showStartPriceTracking = !isSubscribed;
        }

        return showStartPriceTracking;
    }

    /**
     * Builds the appropriate RDS menu item for the current tab (if any).
     *
     * @param currentTab The currently selected tab.
     * @param isNativePage Whether the current page is showing a NativePage.
     * @param showIcon Whether icons should be shown for this menu item.
     * @return The RDS item appropriate for the current conditions (if any).
     */
    protected @Nullable ListItem maybeBuildRequestDesktopSiteListItem(
            @Nullable Tab currentTab, boolean isNativePage, boolean showIcon) {
        // Hide request desktop site on all native pages. Also hide it for desktop Android, which
        // always requests desktop sites.
        boolean itemVisible =
                !isNativePage
                        && currentTab != null
                        && currentTab.getWebContents() != null
                        && !DeviceInfo.isDesktop();

        if (!itemVisible) return null;

        assumeNonNull(currentTab);
        assumeNonNull(currentTab.getWebContents());
        boolean isRequestDesktopSite =
                currentTab.getWebContents().getNavigationController().getUseDesktopUserAgent();

        PropertyModel model =
                AppMenuItemUtils.buildModelForMenuItemWithCheckbox(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.request_desktop_site_id,
                        R.string.menu_request_desktop_site,
                        showIcon ? R.drawable.ic_desktop_windows : 0,
                        R.id.request_desktop_site_check_id,
                        isRequestDesktopSite,
                        isMenuIconAtStart());

        // This title doesn't seem to be displayed by Android, but it is used to set up
        // accessibility text in {@link AppMenuAdapter#setupMenuButton}.
        model.set(
                AppMenuItemProperties.TITLE_CONDENSED,
                isRequestDesktopSite
                        ? mContext.getString(R.string.menu_request_desktop_site_on)
                        : mContext.getString(R.string.menu_request_desktop_site_off));

        return new ListItem(AppMenuItemType.TITLE_BUTTON, model);
    }

    /** Return whether auto darkening is enabled for the current Tab. */
    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    @Contract("null, _-> false")
    public boolean shouldShowAutoDarkItem(@Nullable Tab currentTab, boolean isNativePage) {
        Profile profile = mTabModelSelector.getCurrentModel().getProfile();
        assert profile != null;
        boolean isFlagEnabled =
                ChromeFeatureList.isEnabled(
                        ChromeFeatureList.DARKEN_WEBSITES_CHECKBOX_IN_THEMES_SETTING);
        boolean isFeatureEnabled =
                WebContentsDarkModeController.isFeatureEnabled(mContext, profile);

        return currentTab != null && !isNativePage && isFlagEnabled && isFeatureEnabled;
    }

    /** Construct the ListItem for the auto darkening menu item. */
    protected ListItem buildAutoDarkItem(Tab currentTab, boolean isNativePage, boolean showIcon) {
        assert shouldShowAutoDarkItem(currentTab, isNativePage);
        boolean isEnabled =
                WebContentsDarkModeController.isEnabledForUrl(
                        assumeNonNull(mTabModelSelector.getCurrentModel().getProfile()),
                        currentTab.getUrl());
        return new ListItem(
                AppMenuItemType.TITLE_BUTTON,
                AppMenuItemUtils.buildModelForMenuItemWithCheckbox(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.auto_dark_web_contents_id,
                        R.string.menu_auto_dark_web_contents,
                        showIcon ? R.drawable.ic_brightness_medium_24dp : 0,
                        R.id.auto_dark_web_contents_check_id,
                        isEnabled,
                        isMenuIconAtStart()));
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public boolean isIncognitoEnabled() {
        return IncognitoUtils.isIncognitoModeEnabled(
                assumeNonNull(mTabModelSelector.getCurrentModel().getProfile()));
    }

    static void setPageBookmarkedForTesting(Boolean bookmarked) {
        sItemBookmarkedForTesting = bookmarked;
        ResettersForTesting.register(() -> sItemBookmarkedForTesting = null);
    }

    /**
     * Builds the appropriate share menu item.
     *
     * @param showIcon Whether icons should be shown for this menu item.
     * @return The share list item.
     */
    protected ListItem buildShareListItem(boolean showIcon) {
        Profile profile = mTabModelSelector.getCurrentModel().getProfile();
        Pair<@Nullable Drawable, @Nullable CharSequence> directShare =
                profile != null
                        ? ShareHelper.getShareableIconAndNameForText(profile)
                        : Pair.create(null, null);
        if (directShare.first != null) {
            CharSequence directShareTitle = directShare.second;
            if (directShareTitle != null) {
                directShareTitle =
                        mContext.getString(R.string.accessibility_menu_share_via, directShareTitle);
            }
            return new ListItem(
                    AppMenuItemType.TITLE_BUTTON,
                    AppMenuItemUtils.buildModelForMenuItemWithSecondaryButton(
                            mContext,
                            mAppMenuItemTheme,
                            R.id.share_menu_id,
                            R.string.menu_share_page,
                            showIcon ? R.drawable.ic_share_white_24dp : Resources.ID_NULL,
                            R.id.direct_share_menu_id,
                            directShareTitle,
                            directShare.first,
                            isMenuIconAtStart()));
        } else {
            return new ListItem(
                    showIcon
                            ? AppMenuHandler.AppMenuItemType.STANDARD
                            : AppMenuHandler.AppMenuItemType.STANDARD_NO_ICON,
                    AppMenuItemUtils.buildModelForStandardMenuItem(
                            mContext,
                            mAppMenuItemTheme,
                            R.id.share_menu_id,
                            R.string.menu_share_page,
                            showIcon ? R.drawable.ic_share_white_24dp : Resources.ID_NULL,
                            isMenuIconAtStart()));
        }
    }

    /** Records user clicking on the menu button in New tab page. */
    @Override
    public void onMenuShown() {
        Tab currentTab = mActivityTabProvider.get();
        if (currentTab != null
                && UrlUtilities.isNtpUrl(currentTab.getUrl())
                && !currentTab.isIncognito()) {
            BrowserUiUtils.recordModuleClickHistogram(ModuleTypeOnStartAndNtp.MENU_BUTTON);
        }
        switch (getMenuGroup()) {
            case MenuGroup.PAGE_MENU:
                RecordUserAction.record("MobileMenuShow.PageMenu");
                break;
            case MenuGroup.OVERVIEW_MODE_MENU:
                RecordUserAction.record("MobileMenuShow.OverviewModeMenu");
                break;
            case MenuGroup.TABLET_EMPTY_MODE_MENU:
                RecordUserAction.record("MobileMenuShow.TabletEmptyModeMenu");
                break;
            case MenuGroup.INVALID: // fallthrough
            default:
                // Intentional noop.
        }
    }

    public @StringRes int getAddToGroupMenuItemString(@Nullable TabGroupId currentTabGroupId) {
        TabModel tabModel = mTabModelSelector.getCurrentModel();
        Profile profile = tabModel.getProfile();
        TabGroupSyncService syncService =
                profile != null && !profile.isOffTheRecord()
                        ? TabGroupSyncServiceFactory.getForProfile(profile)
                        : null;
        GroupWindowChecker windowChecker = new GroupWindowChecker(mContext, syncService, tabModel);
        return TabGroupUiUtils.getAddToGroupMenuItemString(
                currentTabGroupId, windowChecker.hasOtherGroups(currentTabGroupId));
    }

    /** Returns whether to show the open in app menu item. */
    @EnsuresNonNullIf("mOpenInAppMenuItemProvider")
    protected boolean shouldShowOpenInAppItem() {
        return mOpenInAppMenuItemProvider != null
                && mOpenInAppMenuItemProvider.getOpenInAppInfoForMenuItem() != null;
    }

    /** Returns a new open in app menu item. */
    @RequiresNonNull("mOpenInAppMenuItemProvider")
    protected ListItem buildOpenInAppItem() {
        var info = mOpenInAppMenuItemProvider.getOpenInAppInfoForMenuItem();
        assert info != null;

        PropertyModel model =
                AppMenuItemUtils.buildBaseModelForTextItem(
                                mAppMenuItemTheme, R.id.open_in_app_menu_id, isMenuIconAtStart())
                        .with(AppMenuItemProperties.TITLE, mContext.getString(R.string.open_in_app))
                        .build();
        if (info.appIcon != null) {
            model.set(AppMenuItemProperties.ICON, info.appIcon);
            model.set(AppMenuItemProperties.ICON_NO_TINT, true);
        } else {
            model.set(
                    AppMenuItemProperties.ICON,
                    ContextCompat.getDrawable(mContext, R.drawable.open_in_new_tab));
        }
        if (info.appName != null) {
            model.set(
                    AppMenuItemProperties.TITLE_CONDENSED,
                    mContext.getString(R.string.open_in_app_desc, info.appName));
        }
        return new ListItem(AppMenuItemType.STANDARD, model);
    }

    @Override
    public void registerCustomViewBinders(
            ModelListAdapter modelListAdapter,
            SparseArray<BiFunction<Context, PropertyModel, Integer>> customSizingSuppliers) {
        modelListAdapter.registerType(
                CustomMenuItemType.ZOOM_ITEM,
                new LayoutViewBuilder<>(R.layout.page_zoom_menu_item),
                PageZoomMenuItemViewBinder::bind);
    }

    @Contract("null -> false")
    protected boolean shouldShowPageZoomItem(@Nullable Tab currentTab) {
        if (currentTab == null) return false;

        // If the bottom sheet is currently expanded, remove the menu option.
        WindowAndroid windowAndroid = currentTab.getWindowAndroid();
        if (windowAndroid != null) {
            BottomSheetController bottomSheetController =
                    BottomSheetControllerProvider.from(windowAndroid);
            if (bottomSheetController != null && bottomSheetController.isSheetOpen()) {
                return false;
            }
        }

        return shouldShowWebContentsDependentMenuItem(currentTab)
                && PageZoomUtils.shouldShowZoomMenuItem(mContext);
    }

    protected boolean shouldShowLffPageZoomItem() {
        return DeviceFormFactor.isNonMultiDisplayContextOnTablet(mContext);
    }

    private PropertyModel buildNewPageZoomModel() {
        PropertyKey[] keys =
                PropertyModel.concatKeys(
                        AppMenuItemProperties.ALL_KEYS, PageZoomProperties.ALL_KEYS_FOR_MENU_ITEM);
        Drawable icon =
                shouldShowIconBeforeItem()
                        ? AppCompatResources.getDrawable(mContext, R.drawable.ic_zoom)
                        : null;
        PropertyModel model =
                AppMenuItemUtils.populateBaseModelForTextItem(
                                new PropertyModel.Builder(keys),
                                mAppMenuItemTheme,
                                R.id.page_zoom_id,
                                isMenuIconAtStart())
                        .with(
                                AppMenuItemProperties.TITLE,
                                mContext.getString(R.string.page_zoom_menu_title))
                        .with(
                                AppMenuItemProperties.TITLE_CONDENSED,
                                mContext.getString(R.string.page_zoom_menu_title))
                        .with(AppMenuItemProperties.MENU_ITEM_ID, R.id.page_zoom_id)
                        .with(AppMenuItemProperties.ICON, icon)
                        .with(
                                PageZoomProperties.IMMERIVE_MODE_ENABLED,
                                ChromeFeatureList.sAndroidZoomImmersive.isEnabled())
                        .build();
        return model;
    }

    protected ListItem buildPageZoomItem(Tab currentTab) {
        assert shouldShowPageZoomItem(currentTab);
        if (shouldShowLffPageZoomItem()) {
            assert mPageZoomMenuItemCoordinator != null;
            PropertyModel model = buildNewPageZoomModel();
            mPageZoomMenuItemCoordinator.setModel(model);
            return new ListItem(CustomMenuItemType.ZOOM_ITEM, model);
        }
        if (ChromeFeatureList.sAndroidZoomImmersive.isEnabled()) {
            return new ListItem(
                    AppMenuItemType.TITLE_BUTTON,
                    AppMenuItemUtils.buildModelForMenuItemWithSecondaryButton(
                            mContext,
                            mAppMenuItemTheme,
                            R.id.page_zoom_id,
                            R.string.page_zoom_menu_title,
                            shouldShowIconBeforeItem() ? R.drawable.ic_zoom : Resources.ID_NULL,
                            R.id.fullscreen_button,
                            mContext.getString(
                                    R.string.page_zoom_fullscreen_button_content_description),
                            assumeNonNull(
                                    AppCompatResources.getDrawable(
                                            mContext, R.drawable.ic_fullscreen_enter)),
                            isMenuIconAtStart()));
        }
        return new ListItem(
                AppMenuItemType.STANDARD,
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.page_zoom_id,
                        R.string.page_zoom_menu_title,
                        shouldShowIconBeforeItem() ? R.drawable.ic_zoom : 0,
                        isMenuIconAtStart()));
    }

    protected @Nullable Profile getProfileFromTabModel() {
        TabModel model = mTabModelSelector.getModel(false);
        return model != null ? model.getProfile() : null;
    }

    protected boolean shouldShowExtensionsItem() {
        Profile profile = getProfileFromTabModel();
        return profile != null && ExtensionUi.isEnabled(profile);
    }

    public static boolean isSubmenusEnabled(Context context) {
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.SUBMENUS_IN_APP_MENU)) {
            return true;
        }
        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(context)
                && !DeviceInfo.isFoldable()
                && ChromeFeatureList.isEnabled(ChromeFeatureList.SUBMENUS_IN_APP_MENU_LFF)) {
            return true;
        }
        return false;
    }
}
