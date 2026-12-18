// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;

import androidx.annotation.CallSuper;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabUtils;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.ui.browser_window.NativeBrowserWindowInterface;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabStripCollection;
import org.chromium.content_public.browser.AdditionalNavigationParams;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ResourceRequestBody;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.CompletableFuture;

/** Bridges between the C++ and Java {@link TabModel} interfaces. */
@NullMarked
public abstract class TabModelJniBridge implements TabModelInternal {
    @JniType("::TabModelJniBridge")
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public interface NativeTabModelJniBridge extends JniTypeToken {}

    private final Profile mProfile;

    /** Native TabModelJniBridge pointer, which will be set by {@link #initializeNative()}. */
    private @Nullable JniUniquePtr<NativeTabModelJniBridge> mNativeTabModelJniBridge;

    private boolean mIsAssociatedWithBrowserWindow;

    /**
     * @param profile The profile this TabModel belongs to.
     */
    public TabModelJniBridge(Profile profile) {
        mProfile = profile;
    }

    /**
     * Initializes the native-side counterpart to this class.
     *
     * @param activityType The type of activity this TabModel was created in.
     * @param customTabProfileType The profile type of the custom tab, or null if not a custom tab.
     * @param tabModelType The type of the TabModel.
     */
    @CallSuper
    protected void initializeNative(
            @ActivityType int activityType,
            @Nullable @CustomTabProfileType Integer customTabProfileType,
            @TabModelType int tabModelType) {
        assert mNativeTabModelJniBridge == null;
        mNativeTabModelJniBridge =
                TabModelJniBridgeJni.get()
                        .init(this, mProfile, activityType, customTabProfileType, tabModelType);
    }

    /** Returns whether the native-side pointer has been initialized. */
    public boolean isNativeInitialized() {
        return mNativeTabModelJniBridge != null;
    }

    @CalledByNative
    @Nullable JniPtr<NativeTabModelJniBridge> getNativePtr() {
        return mNativeTabModelJniBridge;
    }

    @Override
    @CallSuper
    public @TabDestroyStatus int destroy() {
        var nativePtr = mNativeTabModelJniBridge;
        if (nativePtr != null) {
            // This will invalidate all other native references to this object in child classes.
            mNativeTabModelJniBridge = null;
            nativePtr.destroy();
        }
        return TabDestroyStatus.NO_SHUTDOWN;
    }

    @Override
    public boolean isIncognito() {
        return mProfile.isOffTheRecord();
    }

    @Override
    public boolean isOffTheRecord() {
        return mProfile.isOffTheRecord();
    }

    @Override
    public boolean isIncognitoBranded() {
        return mProfile.isIncognitoBranded();
    }

    @Override
    @CalledByNative
    public abstract int index();

    @Override
    @CalledByNative
    public abstract int getCount();

    @Override
    @CalledByNative
    public abstract @JniType("TabAndroid*") @Nullable Tab getTabAt(int index);

    @CalledByNative
    protected int getIndexOfTab(@JniType("TabAndroid*") Tab tab) {
        return indexOf(tab);
    }

    @Override
    @CalledByNative
    public abstract @JniType("std::vector<TabAndroid*>") List<Tab> getOrderedMultiSelectedTabs();

    @CalledByNative
    public boolean hasTab(@JniType("TabAndroid*") @Nullable Tab tab) {
        if (tab == null) return false;
        return getTabById(tab.getId()) == tab;
    }

    @CalledByNative
    private boolean hasForegroundTab(@JniType("TabAndroid*") Tab tab) {
        return getForegroundTabsSupplier().get().contains(tab);
    }

    @Override
    public Profile getProfile() {
        return mProfile;
    }

    @Override
    public void associateWithBrowserWindow(
            JniPtr<NativeBrowserWindowInterface> nativeAndroidBrowserWindow) {
        // Ensure this isn't set multiple times.
        assert !mIsAssociatedWithBrowserWindow;

        mIsAssociatedWithBrowserWindow = true;
        TabModelJniBridgeJni.get()
                .associateWithBrowserWindow(
                        assertNonNull(mNativeTabModelJniBridge), nativeAndroidBrowserWindow);
    }

    @Override
    public void dissociateWithBrowserWindow() {
        assert mIsAssociatedWithBrowserWindow;

        TabModelJniBridgeJni.get()
                .dissociateWithBrowserWindow(assertNonNull(mNativeTabModelJniBridge));
        mIsAssociatedWithBrowserWindow = false;
    }

    @CalledByNative
    @Override
    public abstract boolean isActiveModel();

    /** Returns whether the model is done initializing itself and should be used in native. */
    public abstract boolean isInitializationComplete();

    /**
     * Required to be called before this object is ready for most usage. Used to indicate all tabs
     * have been loaded and native is ready. This is only called for non-Incognito tab models.
     */
    public abstract void completeInitialization();

    @Override
    public void broadcastSessionRestoreComplete() {
        assert isInitializationComplete();
        TabModelJniBridgeJni.get()
                .broadcastSessionRestoreComplete(assertNonNull(mNativeTabModelJniBridge));
    }

    @Override
    public @Nullable Integer getNativeSessionId() {
        var nativePtr = mNativeTabModelJniBridge;
        if (nativePtr == null) {
            return null;
        }

        return TabModelJniBridgeJni.get().getNativeSessionId(nativePtr);
    }

    @Override
    public @Nullable Tab duplicateTab(Tab tab) {
        return TabModelJniBridgeJni.get()
                .duplicateTab(assertNonNull(mNativeTabModelJniBridge), tab);
    }

    /**
     * Called by subclasses when a Tab is added to the TabModel.
     *
     * @param tab Tab being added to the model.
     */
    protected void tabAddedToModel(Tab tab) {
        var nativePtr = mNativeTabModelJniBridge;
        if (nativePtr != null) {
            TabModelJniBridgeJni.get().tabAddedToModel(nativePtr, tab);
        }
    }

    protected void moveTabToWindowForTesting(
            Tab tab, JniPtr<NativeBrowserWindowInterface> browserWindow, int newIndex) {
        TabModelJniBridgeJni.get()
                .moveTabToWindowForTesting( // IN-TEST
                        assertNonNull(mNativeTabModelJniBridge), tab, browserWindow, newIndex);
    }

    protected boolean moveTabGroupToWindowForTesting(
            TabGroupId tabGroupId,
            JniPtr<NativeBrowserWindowInterface> browserWindow,
            int newIndex) {
        return TabModelJniBridgeJni.get()
                .moveTabGroupToWindowForTesting( // IN-TEST
                        assertNonNull(mNativeTabModelJniBridge),
                        tabGroupId,
                        browserWindow,
                        newIndex);
    }

    /**
     * Sets the TabModel's index.
     *
     * @param index Index of the Tab to select.
     */
    @CalledByNative
    private void setIndex(int index) {
        TabModelUtils.setIndex(this, index);
    }

    /**
     * Closes all tabs. This bypasses protections for shared tab groups where placeholder tabs are
     * created to ensure collaboration data is not destroyed. Prefer {@link #closeTabAt()} to ensure
     * collaboration data is not destroyed by mistake. This is primarily intended for test usage
     * where the loss of collaboration data is acceptable.
     */
    @CalledByNative
    private void forceCloseAllTabs() {
        // Tests need to use forceCloseTabs here. If a native test has left a shared tab group open
        // the protections of TabRemover#closeTabs will kick in and when trying to close all tabs
        // and we won't actually close all tabs. Disallow undo since all pending closures are
        // committed immediately below, avoiding wasted UndoBarController view inflation.
        getTabRemover().forceCloseTabs(TabClosureParams.closeAllTabs().allowUndo(false).build());
        commitAllTabClosures();
    }

    /**
     * Closes the Tab at a particular index.
     *
     * @param index Index of the tab to close.
     */
    @CalledByNative
    private void closeTabAt(int index) {
        Tab tab = getTabAt(index);
        if (tab == null) return;

        closeTab(tab);
    }

    /**
     * Closes the given Tab.
     *
     * @param tab The {@link Tab} to close.
     */
    @CalledByNative
    private void closeTab(@JniType("TabAndroid*") Tab tab) {
        // This behavior is safe for existing native callers (devtools, and a few niche features).
        // If this is ever to be used more regularly from native the ability to specify
        // `allowDialog` should be exposed.
        getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTab(tab).allowUndo(false).build(),
                        /* allowDialog= */ false);
    }

    /**
     * Returns the incognito {@link TabCreator} if {@code isIncognito} is true, otherwise the
     * regular {@link TabCreator}.
     *
     * <p>Please note that, the {@link TabCreator} and {@link TabCollectionTabModelImpl} are
     * separate instances for {@link ChromeTabbedActivity} and {@link CustomTabActivity} across both
     * regular and Incognito modes which allows us to pass the boolean directly.
     *
     * @param isIncognito Whether to return the incognito or the regular {@link TabCreator}.
     */
    protected abstract TabCreator getTabCreator(boolean isIncognito);

    /**
     * Removes the given Tab from the TabModel without destroying it. This is used in scenarios
     * where the WebContents needs to be retained for future use.
     */
    @CalledByNative
    protected abstract void removeTabWithoutDestroy(@JniType("TabAndroid*") Tab tab);

    /**
     * Creates a Tab with the given WebContents.
     *
     * @param parent The parent tab that creates the new tab.
     * @param profile The profile for which to create the new tab.
     * @param webContents A {@link WebContents} object.
     * @param index The index to create the tab at.
     * @param type The launch type of the tab.
     * @param shouldPin Whether the tab should be pinned.
     * @return Whether or not the Tab was successfully created.
     */
    @CalledByNative
    private @JniType("TabAndroid*") @Nullable Tab createTabWithWebContents(
            @JniType("TabAndroid*") @Nullable Tab parent,
            @JniType("Profile*") Profile profile,
            @JniType("content::WebContents*") WebContents webContents,
            int index,
            @TabLaunchType int type,
            boolean shouldPin) {
        return getTabCreator(profile.isOffTheRecord())
                .createTabWithWebContents(
                        parent,
                        shouldPin,
                        webContents,
                        type,
                        index,
                        /* addTabToModel= */ CompletableFuture.completedFuture(true));
    }

    /**
     * Creates a frozen Tab in an archived TabModel from a serialized {@link WebContentsState}
     * buffer without instantiating a {@link WebContents}.
     *
     * @param buffer Direct {@link ByteBuffer} containing the serialized {@link WebContentsState}.
     * @param stateVersion Version of the serialized {@link WebContentsState} format.
     * @param index The index to create the tab at.
     * @param type The launch type of the tab.
     * @param shouldPin Whether the tab should be pinned.
     * @return The newly created {@link Tab}, or null if creation failed.
     */
    @CalledByNative
    protected @JniType("TabAndroid*") @Nullable Tab createFrozenTab(
            ByteBuffer buffer,
            int stateVersion,
            int index,
            @TabLaunchType int type,
            boolean shouldPin) {
        assert getTabModelType() == TabModelType.ARCHIVED;
        assert !isOffTheRecord();

        TabState state = new TabState();
        state.contentsState = new WebContentsState(buffer, stateVersion);
        state.timestampMillis = System.currentTimeMillis();
        state.tabLaunchTypeAtCreation = type;
        state.isPinned = shouldPin;
        return getTabCreator(/* isIncognito= */ false)
                .createFrozenTab(state, Tab.INVALID_TAB_ID, index, type);
    }

    /**
     * Insert the given WebContents to a new Tab.
     *
     * @param index The index to create the tab at.
     * @param webContents A {@link WebContents} object.
     * @param shouldPin Whether the tab should be pinned.
     * @param tabGroupId The group that the tab should be added to (optional).
     * @return The newly created tab.
     */
    @CalledByNative
    private @JniType("TabAndroid*") @Nullable Tab insertWebContentsAt(
            int index,
            @JniType("content::WebContents*") WebContents webContents,
            boolean shouldPin,
            @JniType("std::optional<tab_groups::TabGroupId>") @Nullable TabGroupId tabGroupId) {
        Tab tab =
                createTabWithWebContents(
                        null,
                        mProfile,
                        webContents,
                        index,
                        TabLaunchType.FROM_TAB_LIST_INTERFACE,
                        shouldPin);
        if (tab != null && tabGroupId != null) {
            addTabsToGroup(tabGroupId, List.of(tab));
        }
        return tab;
    }

    @CalledByNative
    @VisibleForTesting
    public void openNewTab(
            @JniType("TabAndroid*") Tab parent,
            @JniType("GURL") GURL url,
            @JniType("std::optional<url::Origin>") @Nullable Origin initiatorOrigin,
            @JniType("std::string") String extraHeaders,
            ResourceRequestBody postData,
            int disposition,
            boolean persistParentage,
            boolean isRendererInitiated,
            boolean hasUserGesture,
            @Nullable AdditionalNavigationParams additionalNavigationParams) {
        if (parent.isClosing()) {
            if (additionalNavigationParams != null) {
                additionalNavigationParams.destroy();
            }
            return;
        }

        boolean isOffTheRecord = parent.isOffTheRecord();
        @TabLaunchType int tabLaunchType = TabLaunchType.FROM_LONGPRESS_FOREGROUND;

        switch (disposition) {
            case WindowOpenDisposition.NEW_WINDOW:
                tabLaunchType = TabLaunchType.FROM_LINK_CREATING_NEW_WINDOW;
                break;
            case WindowOpenDisposition.NEW_FOREGROUND_TAB:
                tabLaunchType =
                        parent.getTabGroupId() == null
                                ? TabLaunchType.FROM_LONGPRESS_FOREGROUND
                                : TabLaunchType.FROM_LONGPRESS_FOREGROUND_IN_GROUP;
                break;
            case WindowOpenDisposition.NEW_POPUP: // fall through
            case WindowOpenDisposition.NEW_BACKGROUND_TAB:
                tabLaunchType =
                        parent.getTabGroupId() == null
                                ? TabLaunchType.FROM_LONGPRESS_BACKGROUND
                                : TabLaunchType.FROM_LONGPRESS_BACKGROUND_IN_GROUP;
                break;
            case WindowOpenDisposition.OFF_THE_RECORD:
                isOffTheRecord = true;
                break;
            default:
                assert false;
        }

        LoadUrlParams loadUrlParams = new LoadUrlParams(url);
        loadUrlParams.setInitiatorOrigin(initiatorOrigin);
        loadUrlParams.setVerbatimHeaders(extraHeaders);
        loadUrlParams.setPostData(postData);
        loadUrlParams.setIsRendererInitiated(isRendererInitiated);
        loadUrlParams.setHasUserGesture(hasUserGesture);
        if (additionalNavigationParams != null) {
            if (isOffTheRecord != parent.isOffTheRecord()) {
                additionalNavigationParams.destroy();
            } else {
                loadUrlParams.setAdditionalNavigationParams(additionalNavigationParams);
            }
        }
        getTabCreator(isOffTheRecord)
                .createNewTab(loadUrlParams, tabLaunchType, persistParentage ? parent : null);
    }

    /**
     * Creates a Tab with the given WebContents for DevTools.
     *
     * @param url URL to show.
     * @param newWindow Whether to open the new tab in a new window.
     * @return The created tab or null if the tab could not be created.
     */
    @CalledByNative
    private @JniType("TabAndroid*") @Nullable Tab createNewTabForDevTools(
            @JniType("GURL") GURL url, boolean newWindow) {
        LoadUrlParams loadParams = new LoadUrlParams(url);
        @TabLaunchType int launchType = TabLaunchType.FROM_CHROME_UI;
        if (!newWindow
                || MultiWindowUtils.getInstanceCount(PersistedInstanceType.ACTIVE)
                        >= MultiWindowUtils.getMaxInstances()) {
            return getTabCreator(/* isIncognito= */ false)
                    .createNewTab(loadParams, launchType, null);
        }

        // Creating a new window is asynchronous on Android, so create a background tab that we can
        // return immediately and reparent it into a new window.
        WarmupManager warmupManager = WarmupManager.getInstance();
        Tab parentTab = TabModelUtils.getCurrentTab(this);
        // WARNING: parentTab could be null if all tabs were closed; however, getting an activity
        // context from this class is infeasible for the remaining code. For now this seems to
        // not be called from a 0-tab state.
        assumeNonNull(parentTab);
        Profile profile = parentTab.getProfile();
        warmupManager.createRegularSpareTab(profile);
        Tab tab = warmupManager.takeSpareTab(profile, /* initiallyHidden= */ false, launchType);
        tab.loadUrl(loadParams);

        MultiInstanceOrchestratorFactory.getInstance()
                .moveTabsToNewWindow(
                        TabUtils.getActivity(parentTab),
                        Collections.singletonList(tab),
                        /* finalizeCallback= */ null,
                        NewWindowAppSource.DEV_TOOLS);

        return tab;
    }

    /**
     * Returns the list of non-custom tabs that have {@link
     * Tab#getLastNavigationCommittedTimestampMillis()} within the time range [beginTimeMs,
     * endTimeMs).
     */
    @VisibleForTesting
    public List<Tab> getTabsNavigatedInTimeWindow(long beginTimeMs, long endTimeMs) {
        List<Tab> tabList = new ArrayList<>();
        for (Tab tab : this) {
            if (tab.isCustomTab()) continue;

            final long recentNavigationTime = tab.getLastNavigationCommittedTimestampMillis();
            if (recentNavigationTime >= beginTimeMs && recentNavigationTime < endTimeMs) {
                tabList.add(tab);
            }
        }
        return tabList;
    }

    /**
     * Returns the count of non-custom tabs that have a {@link
     * Tab#getLastNavigationCommittedTimestampMillis()} within the time range [beginTimeMs,
     * endTimeMs).
     */
    @CalledByNative
    @VisibleForTesting
    public int getTabCountNavigatedInTimeWindow(long beginTimeMs, long endTimeMs) {
        return getTabsNavigatedInTimeWindow(beginTimeMs, endTimeMs).size();
    }

    /**
     * Closes non-custom tabs that have a {@link Tab#getLastNavigationCommittedTimestampMillis()}
     * within the time range [beginTimeMs, endTimeMs).
     */
    @CalledByNative
    @VisibleForTesting
    public void closeTabsNavigatedInTimeWindow(long beginTimeMs, long endTimeMs) {
        List<Tab> tabsToClose = getTabsNavigatedInTimeWindow(beginTimeMs, endTimeMs);
        if (tabsToClose.isEmpty()) return;

        var params =
                TabClosureParams.closeTabs(tabsToClose)
                        .allowUndo(false)
                        .saveToTabRestoreService(false)
                        .tabClosingSource(TabClosingSource.CLEAR_BROWSING_DATA)
                        .build();

        getTabRemover().closeTabs(params, /* allowDialog= */ false);

        if (TabModel.isDormantTabModel(getTabModelType())) return;

        // Open a new tab if all tabs are closed.
        for (Tab tab : this) {
            if (!tab.isCustomTab()) {
                return;
            }
        }
        TabCreatorUtil.launchNtp(getTabCreator(/* isIncognito= */ false));
    }

    @CalledByNative
    @Override
    public abstract @Nullable JniPtr<TabStripCollection> getTabStripCollection();

    /** Returns whether or not a sync session is currently being restored. */
    @CalledByNative
    protected abstract boolean isSessionRestoreInProgress();

    /**
     * Opens a tab programmatically.
     *
     * @param url URL to show, or empty to open the new tab page.
     * @param index Index for the tab, it will ignore if it is invalid.
     * @param launchType How the tab is being launched.
     */
    @CalledByNative
    @VisibleForTesting
    public @JniType("TabAndroid*") @Nullable Tab openTabProgrammatically(
            @JniType("GURL") GURL url, int index, @TabLaunchType int launchType) {
        if (url.isEmpty()) {
            url = UrlConstantResolverFactory.getForProfile(mProfile).getNtpGurl();
        }
        LoadUrlParams loadParams = new LoadUrlParams(url);
        return getTabCreator(isOffTheRecord())
                .createNewTab(loadParams, launchType, /* parent= */ null, index);
    }

    @CalledByNative
    protected static void setOpenerForTab(
            @JniType("TabAndroid*") Tab target, @JniType("TabAndroid*") Tab opener) {
        target.setParentId(opener.getId());
    }

    @CalledByNative
    private @JniType("TabAndroid*") @Nullable Tab getOpenerForTab(
            @JniType("TabAndroid*") Tab target) {
        return getTabById(target.getParentId());
    }

    /**
     * Highlights a given list of tabs and makes one of them the active tab.
     *
     * <p>This operation is destructive; the given {@code tabs} are added to the current
     * multi-selection set after clearing previously selected tabs.
     *
     * @param tabToActivate The {@link Tab} to set as active. Must be present in the {@code tabs}
     *     list.
     * @param tabs The list of {@link Tab}s to highlight. Must not be empty.
     */
    @CalledByNative
    protected void highlightTabs(
            @JniType("TabAndroid*") Tab tabToActivate,
            @JniType("std::vector<TabAndroid*>") List<Tab> tabs) {
        assert !tabs.isEmpty() : "The provided tab list cannot be empty.";
        assert tabToActivate != null : "tabToActivate cannot be null";
        Set<Integer> tabIds = new LinkedHashSet<>();
        for (Tab tab : tabs) tabIds.add(tab.getId());
        assert tabIds.contains(tabToActivate.getId()) : "tabToActivate not found in tab list";
        clearMultiSelection(/* notifyObservers= */ false);
        setIndex(indexOf(tabToActivate));
        setTabsMultiSelected(tabIds, /* isSelected= */ true);
    }

    @CalledByNative
    protected abstract void moveTabToIndex(@JniType("TabAndroid*") Tab tab, int newIndex);

    @Override
    @CalledByNative
    public abstract void moveGroupToIndex(
            @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId, int newIndex);

    @CalledByNative
    protected abstract @JniType("std::vector<TabAndroid*>") List<Tab> getAllTabs();

    /** Returns the highlighted (multi-selected) tabs in ascending tab-strip index order. */
    @CalledByNative
    protected abstract @JniType("std::vector<TabAndroid*>") List<Tab> getHighlightedTabs();

    @Override
    @CalledByNative
    public abstract boolean containsTabGroup(
            @JniType("tab_groups::TabGroupId") @Nullable TabGroupId tabGroupId);

    /** Returns a list of tab groups in this tab model. Order is not guaranteed. */
    @CalledByNative
    protected abstract @JniType("std::vector<tab_groups::TabGroupId>") List<TabGroupId>
            listTabGroups();

    @Override
    @CalledByNative
    public abstract @JniType("std::u16string") String getTabGroupTitle(
            @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

    @Override
    @CalledByNative
    public abstract int getTabGroupColor(@JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

    @Override
    @CalledByNative
    public abstract boolean getTabGroupCollapsed(
            @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

    /**
     * Returns two integers representing a range of tab indices. The range is non-inclusive and
     * spans (startIndex, endIndex + 1).
     */
    @CalledByNative
    protected abstract @JniType("std::vector<int32_t>") int[] getTabGroupTabIndices(
            @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId);

    @CalledByNative
    protected abstract @JniType("std::optional<tab_groups::TabGroupId>") @Nullable TabGroupId
            createTabGroup(@JniType("std::vector<TabAndroid*>") List<Tab> tabs);

    /**
     * Sets the visual data for the specified tab group.
     *
     * @param tabGroupId The ID of the tab group.
     * @param title The title to assign to the tab group.
     * @param colorId The {@link TabGroupColorId} to assign to the tab group.
     * @param isCollapsed Whether the tab group is collapsed.
     */
    @CalledByNative
    protected abstract void setTabGroupVisualData(
            @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId,
            @JniType("std::u16string") String title,
            @TabGroupColorId int colorId,
            boolean isCollapsed);

    @CalledByNative
    protected abstract @JniType("std::optional<tab_groups::TabGroupId>") @Nullable TabGroupId
            addTabsToGroup(
                    @JniType("std::optional<tab_groups::TabGroupId>")
                            @Nullable TabGroupId tabGroupId,
                    @JniType("std::vector<TabAndroid*>") List<Tab> tabs);

    @CalledByNative
    protected void ungroup(@JniType("std::vector<TabAndroid*>") List<Tab> tabs) {
        if (tabs.isEmpty()) return;

        getTabUngrouper().ungroupTabs(tabs, /* trailing= */ true, /* allowDialog= */ false);
    }

    @CalledByNative
    protected void pinTab(@JniType("TabAndroid*") Tab tab) {
        @TabId int tabId = tab.getId();
        if (tabId == Tab.INVALID_TAB_ID) return;

        pinTab(tabId, /* showUngroupDialog= */ false);
    }

    @CalledByNative
    protected void unpinTab(@JniType("TabAndroid*") Tab tab) {
        @TabId int tabId = tab.getId();
        if (tabId == Tab.INVALID_TAB_ID) return;

        unpinTab(tabId);
    }

    @CalledByNative
    private void moveTabToWindowInternal(
            @JniType("TabAndroid*") Tab tab,
            @JniType("ui::WindowAndroid*") WindowAndroid windowAndroid,
            int newIndex) {
        Activity activity = windowAndroid.getActivity().get();
        if (activity == null) return;

        moveTabToWindow(tab, activity, newIndex);
    }

    // TODO(https://crbug.com/495795228): add `bringToFront` parameter to indicate
    // if the destination activity should be activated. See MultiInstanceOrchestrator.
    protected abstract void moveTabToWindow(Tab tab, Activity activity, int newIndex);

    @CalledByNative
    private boolean moveTabGroupToWindowInternal(
            @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId,
            @JniType("ui::WindowAndroid*") WindowAndroid windowAndroid,
            int newIndex) {
        Activity activity = windowAndroid.getActivity().get();
        if (activity == null) return false;

        return moveTabGroupToWindow(tabGroupId, activity, newIndex);
    }

    // TODO(https://crbug.com/495795228): add `bringToFront` parameter to indicate
    // if the destination activity should be activated. See MultiInstanceOrchestrator.
    protected abstract boolean moveTabGroupToWindow(
            TabGroupId tabGroupId, Activity activity, int newIndex);

    @Override
    public int getPinnedTabsCount() {
        // The index of the first non-pinned tab is equivalent to the number of pinned tabs.
        // For example, if there are 3 pinned tabs at indices 0, 1, and 2, the first non-pinned
        // tab will be at index 3. If all tabs are pinned, this will return getCount(). If no
        // tabs are pinned, this will return 0.
        return findFirstNonPinnedTabIndex();
    }

    @Override
    public void setMuteSetting(List<Tab> tabs, boolean mute) {
        TabModelJniBridgeJni.get()
                .setMuteSetting(assertNonNull(mNativeTabModelJniBridge), tabs, mute);
    }

    @Override
    public boolean isMuted(Tab tab) {
        WebContents contents = tab.getWebContents();
        if (contents != null) {
            return contents.isAudioMuted();
        }

        GURL url = tab.getUrl();
        if (url.isEmpty() || UrlUtilities.isChromeScheme(url)) {
            // Chrome URLs don't have content settings, so default to false when WebContents are not
            // available.
            return false;
        }

        @ContentSetting
        int soundSetting =
                WebsitePreferenceBridge.getContentSetting(
                        mProfile, ContentSettingsType.SOUND, url, url);
        return soundSetting == ContentSetting.BLOCK;
    }

    @Override
    public int getActivityTypeForTesting() {
        return TabModelJniBridgeJni.get()
                .getActivityTypeForTesting( // IN-TEST
                        assertNonNull(mNativeTabModelJniBridge));
    }

    @CalledByNative
    private static boolean isTabLaunchedInForeground(
            @TabLaunchType int type,
            boolean isNewTabOffTheRecord,
            boolean isCurrentModelOffTheRecord) {
        return TabModelOrderControllerImpl.willOpenInForeground(
                type, isNewTabOffTheRecord, isCurrentModelOffTheRecord);
    }

    /** Returns whether the model is currently in the process of closing all of its tabs. */
    @CalledByNative
    protected abstract boolean isClosingAllTabs();

    @Override
    @CalledByNative
    public abstract @JniType("std::optional<split_tabs::SplitTabId>") @Nullable SplitTabId
            createSplit(
                    @JniType("std::vector<TabAndroid*>") List<Tab> tabs,
                    @JniType("split_tabs::SplitTabVisualData") SplitTabVisualData visualData);

    @Override
    @CalledByNative
    public abstract void unsplit(@JniType("split_tabs::SplitTabId") SplitTabId splitTabId);

    // TODO(crbug.com/585322789): Remove if TabListInterface::ReverseSplit() is added.
    @CalledByNativeForTesting
    private void reverseSplitForTesting(@JniType("split_tabs::SplitTabId") SplitTabId splitTabId) {
        reverseSplit(splitTabId);
    }

    // TODO(crbug.com/585322789): Remove once TabListInterface::SetSplitTabVisualData() is added.
    @CalledByNativeForTesting
    private void setSplitTabVisualDataForTesting(
            @JniType("split_tabs::SplitTabId") SplitTabId splitTabId,
            @JniType("split_tabs::SplitTabVisualData") SplitTabVisualData visualData) {
        setSplitTabVisualData(splitTabId, visualData);
    }

    @CalledByNative
    private @JniType("std::optional<split_tabs::SplitTabVisualData>") @Nullable SplitTabVisualData
            getSplitTabVisualData(@JniType("split_tabs::SplitTabId") SplitTabId splitTabId) {
        SplitTabData splitTabData = getSplitTabData(splitTabId);
        return splitTabData == null ? null : splitTabData.visualData;
    }

    @Override
    @CalledByNative
    public abstract @JniType("std::set<split_tabs::SplitTabId>") Set<SplitTabId> listSplits();

    @NativeMethods
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public interface Natives {
        JniUniquePtr<NativeTabModelJniBridge> init(
                TabModelJniBridge self,
                @JniType("Profile*") Profile profile,
                @ActivityType int activityType,
                @JniType("std::optional<int32_t>") @CustomTabProfileType
                        @Nullable Integer customTabProfileType,
                @TabModelType int tabModelType);

        void broadcastSessionRestoreComplete(JniPtr<NativeTabModelJniBridge> self);

        void tabAddedToModel(JniPtr<NativeTabModelJniBridge> self, @JniType("TabAndroid*") Tab tab);

        void associateWithBrowserWindow(
                JniPtr<NativeTabModelJniBridge> self,
                JniPtr<NativeBrowserWindowInterface> browserWindow);

        void dissociateWithBrowserWindow(JniPtr<NativeTabModelJniBridge> self);

        void setMuteSetting(
                JniPtr<NativeTabModelJniBridge> self,
                @JniType("std::vector<TabAndroid*>") List<Tab> tabs,
                boolean mute);

        @JniType("TabAndroid*")
        @Nullable Tab duplicateTab(
                JniPtr<NativeTabModelJniBridge> self, @JniType("TabAndroid*") Tab tab);

        void moveTabToWindowForTesting( // IN-TEST
                JniPtr<NativeTabModelJniBridge> self,
                @JniType("TabAndroid*") Tab tab,
                JniPtr<NativeBrowserWindowInterface> browserWindow,
                int newIndex);

        boolean moveTabGroupToWindowForTesting( // IN-TEST
                JniPtr<NativeTabModelJniBridge> self,
                @JniType("tab_groups::TabGroupId") TabGroupId tabGroupId,
                JniPtr<NativeBrowserWindowInterface> browserWindow,
                int newIndex);

        int getNativeSessionId(JniPtr<NativeTabModelJniBridge> self);

        @JniType("chrome::android::ActivityType")
        @ActivityType
        int getActivityTypeForTesting(JniPtr<NativeTabModelJniBridge> self);
    }
}
