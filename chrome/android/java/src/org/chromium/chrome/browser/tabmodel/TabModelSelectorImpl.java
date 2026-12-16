// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.content.Context;
import android.os.Handler;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridge;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntry;
import org.chromium.chrome.browser.tab.SadTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.TabCreator.NeedsTabModel;
import org.chromium.chrome.browser.tabmodel.TabCreator.NeedsTabModelOrderController;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.function.Supplier;

/**
 * This class manages all the ContentViews in the app. As it manipulates views, it must be
 * instantiated and used in the UI Thread. It acts as a TabModel which delegates all TabModel
 * methods to the active model that it contains.
 */
@NullMarked
public class TabModelSelectorImpl extends TabModelSelectorBase {
    public static final int CUSTOM_TABS_SELECTOR_INDEX = -1;

    /** How to capture a thumbnail for a tab. */
    @IntDef({
        ThumbnailCaptureMode.NONE,
        ThumbnailCaptureMode.IMMEDIATE,
        ThumbnailCaptureMode.DEFERRED
    })
    @Target(ElementType.TYPE_USE)
    @Retention(RetentionPolicy.SOURCE)
    private @interface ThumbnailCaptureMode {
        /** Do not capture a thumbnail. */
        int NONE = 0;

        /** Start thumbnail capture immediately. */
        int IMMEDIATE = 1;

        /**
         * Defer starting thumbnail readback until the browser compositor presents the next frame
         * (with a fallback timeout in {@link TabContentManager}).
         */
        int DEFERRED = 2;
    }

    // Type of the Activity for this tab model. Used by sync to determine how to handle restore
    // on cold start.
    private final @SupportedProfileType int mSupportedProfileType;
    private final @ActivityType int mActivityType;
    private final @Nullable @CustomTabProfileType Integer mCustomTabProfileType;
    private final @TabModelType int mTabModelType;
    private final TabModelOrderController mOrderController;
    private final AsyncTabParamsManager mAsyncTabParamsManager;
    private final OneshotSupplier<ProfileProvider> mProfileProviderSupplier;
    private final Context mContext;
    private final @Nullable ModalDialogManager mModalDialogManager;
    private final boolean mIsUndoSupported;
    private final NextTabPolicySupplier mNextTabPolicySupplier;

    /**
     * Tabs that have been requested to be shown (i.e., tabs to hide when switching away or
     * dissolving a Split View). A tab here can still have {@link Tab#isHidden()} returning {@code
     * true} (e.g., while the Activity is stopped, the Tab Switcher is showing, or Incognito re-auth
     * is pending).
     */
    private final Set<Tab> mTabsRequestedToShow = new LinkedHashSet<>();

    private @MonotonicNonNull TabContentManager mTabContentManager;
    private @MonotonicNonNull TabModelSelectorTabObserver mTabModelSelectorTabObserver;
    private @MonotonicNonNull TabModelSelectorTabModelObserver mTabModelSelectorTabModelObserver;

    /**
     * Builds a {@link TabModelSelectorImpl} instance.
     *
     * @param context The activity context.
     * @param modalDialogManager A {@link ModalDialogManager}.
     * @param profileProviderSupplier Provides the Profiles used in this selector.
     * @param tabCreatorManager A {@link TabCreatorManager} instance.
     * @param nextTabPolicySupplier Supplier of a policy to decide which tab to select next.
     * @param asyncTabParamsManager The params manager to use for async tab creation.
     * @param supportUndo Whether a tab closure can be undone.
     * @param activityType Type of the activity for the tab model selector.
     * @param customTabProfileType The profile type of the custom tab, may be null.
     * @param tabModelType The type of the tab model.
     * @param startIncognito Whether to start in incognito mode.
     * @param supportedProfileType The type of profile supported by this selector.
     */
    public TabModelSelectorImpl(
            Context context,
            @Nullable ModalDialogManager modalDialogManager,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            TabCreatorManager tabCreatorManager,
            NextTabPolicySupplier nextTabPolicySupplier,
            AsyncTabParamsManager asyncTabParamsManager,
            boolean supportUndo,
            @ActivityType int activityType,
            @Nullable @CustomTabProfileType Integer customTabProfileType,
            @TabModelType int tabModelType,
            boolean startIncognito,
            @SupportedProfileType int supportedProfileType) {
        super(tabCreatorManager, startIncognito);
        mSupportedProfileType = supportedProfileType;
        mContext = context;
        mModalDialogManager = modalDialogManager;
        mProfileProviderSupplier = profileProviderSupplier;
        mIsUndoSupported = supportUndo;
        mOrderController = new TabModelOrderControllerImpl(this);
        mNextTabPolicySupplier = nextTabPolicySupplier;
        mAsyncTabParamsManager = asyncTabParamsManager;
        mActivityType = activityType;
        mCustomTabProfileType = customTabProfileType;
        mTabModelType = tabModelType;
    }

    @Override
    public void markTabStateInitialized() {
        if (isTabStateInitialized()) return;
        super.markTabStateInitialized();

        if (getModel(false) instanceof TabModelJniBridge model) {
            model.completeInitialization();
        } else {
            assert getModel(false) instanceof StubTabModel
                    : "Normal tab model is null or unexpected type after tab state loaded.";
        }
    }

    /**
     * Should be called once the native library is loaded so that the actual internals of this class
     * can be initialized.
     *
     * @param tabContentProvider A {@link TabContentManager} instance.
     */
    @Override
    public void onNativeLibraryReady(TabContentManager tabContentProvider) {
        assert mTabContentManager == null : "onNativeLibraryReady called twice!";

        ProfileProvider profileProvider = mProfileProviderSupplier.get();
        assert profileProvider != null;

        TabCreator regularTabCreator = getTabCreatorManager().getTabCreator(false);
        TabCreator incognitoTabCreator = getTabCreatorManager().getTabCreator(true);
        mRecentlyClosedBridge =
                new RecentlyClosedBridge(profileProvider.getOriginalProfile(), this);
        Supplier<@Nullable TabModel> regularTabModelSupplier =
                () -> getModel(/* incognito= */ false);
        TabRemover regularTabRemover =
                mModalDialogManager != null
                        ? new TabRemoverImpl(mContext, mModalDialogManager, regularTabModelSupplier)
                        : new PassthroughTabRemover(regularTabModelSupplier);
        TabUngrouper regularTabUngrouper =
                mModalDialogManager != null
                        ? new TabUngrouperImpl(
                                mContext, mModalDialogManager, regularTabModelSupplier)
                        : new PassthroughTabUngrouper(regularTabModelSupplier);
        TabModelInternal normalModel =
                TabModelFactory.createTabModel(
                        profileProvider.getOriginalProfile(),
                        mActivityType,
                        mCustomTabProfileType,
                        regularTabCreator,
                        incognitoTabCreator,
                        mOrderController,
                        tabContentProvider,
                        mNextTabPolicySupplier,
                        mAsyncTabParamsManager,
                        this,
                        regularTabRemover,
                        mIsUndoSupported,
                        mTabModelType,
                        regularTabUngrouper,
                        mSupportedProfileType);
        if (regularTabCreator instanceof NeedsTabModel needsTabModel) {
            needsTabModel.setTabModel(normalModel);
        }
        if (regularTabCreator
                instanceof NeedsTabModelOrderController needsTabModelOrderController) {
            needsTabModelOrderController.setTabModelOrderController(mOrderController);
        }

        TabRemover incognitoTabRemover =
                new PassthroughTabRemover(() -> getModel(/* incognito= */ true));
        TabUngrouper incognitoTabUngrouper =
                new PassthroughTabUngrouper(() -> getModel(/* incognito= */ true));
        IncognitoTabModelInternal incognitoModel =
                TabModelFactory.createIncognitoTabModel(
                        profileProvider,
                        regularTabCreator,
                        incognitoTabCreator,
                        mOrderController,
                        tabContentProvider,
                        mNextTabPolicySupplier,
                        mAsyncTabParamsManager,
                        mActivityType,
                        mCustomTabProfileType,
                        this,
                        incognitoTabRemover,
                        incognitoTabUngrouper,
                        mSupportedProfileType);
        if (incognitoTabCreator instanceof NeedsTabModel needsTabModel) {
            needsTabModel.setTabModel(incognitoModel);
        }
        if (incognitoTabCreator
                instanceof NeedsTabModelOrderController needsTabModelOrderController) {
            needsTabModelOrderController.setTabModelOrderController(mOrderController);
        }
        onNativeLibraryReadyInternal(tabContentProvider, normalModel, incognitoModel);
    }

    @EnsuresNonNull("mTabContentManager")
    @VisibleForTesting
    void onNativeLibraryReadyInternal(
            TabContentManager tabContentProvider,
            TabModelInternal normalModel,
            IncognitoTabModelInternal incognitoModel) {
        mTabContentManager = tabContentProvider;
        initialize(normalModel, incognitoModel);

        assert mTabModelSelectorTabModelObserver == null;
        mTabModelSelectorTabModelObserver =
                new TabModelSelectorTabModelObserver(this) {
                    @Override
                    public void didAddTab(
                            Tab tab,
                            @TabLaunchType int type,
                            @TabCreationState int creationState,
                            boolean markedForSelection) {
                        // Only invalidate if the tab exists in the currently selected model.
                        if (getCurrentModel().getTabById(tab.getId()) != null
                                && (!ChromeFeatureList.sClankStartupTabOptimizations.isEnabled()
                                        || !tab.isFrozen())) {
                            mTabContentManager.invalidateIfChanged(tab.getId(), tab.getUrl());
                        }
                    }

                    @Override
                    public void onSplitTabAdded(
                            SplitTabId splitId, List<Tab> tabs, SplitTabVisualData visualData) {
                        // Creating a Split View does not change the active tab, so
                        // requestToShowTab() is not called to sync the new Split View tabs'
                        // visibility.
                        //
                        // To fix this, we check if both the new Split View and mTabsRequestedToShow
                        // contain the active tab. If so, we add the active tab's new Split View
                        // partner to mTabsRequestedToShow and prepare the partner tab to be shown.
                        //
                        // Note that new Split Views not involving the active tab are ignored since
                        // requestToShowTab() will handle them when a tab in those Split Views
                        // becomes active.
                        Tab currentTab = getCurrentTab();
                        if (currentTab == null
                                || !mTabsRequestedToShow.contains(currentTab)
                                || !tabs.contains(currentTab)) {
                            return;
                        }

                        for (Tab tab : tabs) {
                            if (tab == currentTab) {
                                continue;
                            }

                            // At this point, the current (active) tab is in mTabsRequestedToShow,
                            // so its partner tab should also be there.
                            //
                            // However, if the current tab is hidden, we shouldn't prepare the
                            // partner tab to be shown by calling showTab(). Instead, only add the
                            // partner tab to mTabsRequestedToShow. See the javadoc of
                            // mTabsRequestedToShow for when this case can happen.
                            if (currentTab.isHidden()) {
                                mTabsRequestedToShow.add(tab);
                            } else {
                                showTab(tab, TabSelectionType.FROM_USER);
                            }
                        }
                    }

                    @Override
                    public void onSplitTabRemoved(SplitTabId splitId, List<Tab> tabs) {
                        // Dissolving a Split View in place ("unsplit" or closing/removing the
                        // inactive pane) does not change the active tab, so requestToShowTab() is
                        // not called to sync the removed Split View tabs' visibility.
                        //
                        // To fix this, we check if both the removed Split View and
                        // mTabsRequestedToShow contain the active tab. If so, we hide the active
                        // tab's ex-partner tab (which also removes it from mTabsRequestedToShow).
                        //
                        // Note that removed Split Views not involving the active tab are ignored
                        // since their tabs are not in mTabsRequestedToShow.
                        Tab currentTab = getCurrentTab();
                        if (currentTab == null
                                || !mTabsRequestedToShow.contains(currentTab)
                                || !tabs.contains(currentTab)) {
                            return;
                        }

                        for (Tab tab : tabs) {
                            if (tab != currentTab) {
                                hideTab(tab, ThumbnailCaptureMode.DEFERRED);
                            }
                        }
                    }
                };

        assert mTabModelSelectorTabObserver == null;
        mTabModelSelectorTabObserver =
                new TabModelSelectorTabObserver(this) {
                    @Override
                    public void onUrlUpdated(Tab tab) {
                        TabModel model = getModelForTabId(tab.getId());
                        if (model == getCurrentModel()) {
                            mTabContentManager.invalidateIfChanged(tab.getId(), tab.getUrl());
                        }
                    }

                    @Override
                    public void onPageLoadStarted(Tab tab, GURL url) {
                        mTabContentManager.invalidateIfChanged(tab.getId(), tab.getUrl());
                    }

                    @Override
                    public void onCrash(Tab tab) {
                        if (SadTab.isShowing(tab)) {
                            mTabContentManager.removeTabThumbnail(tab.getId());
                        }
                    }

                    @Override
                    public void onActivityAttachmentChanged(
                            Tab tab, @Nullable WindowAndroid window) {
                        if (window == null) {
                            if (isReparentingInProgress()) {
                                AsyncTabParams params =
                                        mAsyncTabParamsManager.getAsyncTabParams().get(tab.getId());
                                if (params != null
                                        && params.defersDetachFrom(TabModelSelectorImpl.this)) {
                                    return;
                                }
                            }

                            TabModel tabModel = getModel(tab.isIncognito());
                            if (tabModel.getTabById(tab.getId()) == null) return;

                            // Do not currently support moving grouped tabs.
                            if (tabModel.isTabInTabGroup(tab)) {
                                tabModel.getTabUngrouper()
                                        .ungroupTabs(
                                                Collections.singletonList(tab),
                                                /* trailing= */ true,
                                                /* allowDialog= */ false);
                            }

                            tabModel.getTabRemover().removeTab(tab, /* allowDialog= */ false);
                        }
                    }

                    @Override
                    public void onCloseContents(Tab tab) {
                        closeTab(
                                TabClosureParams.closeTab(tab)
                                        .allowUndo(/* allowUndo= */ false)
                                        .build());
                    }
                };
    }

    @Override
    public void openMostRecentlyClosedEntry(TabModel tabModel) {
        assert tabModel == getModel(false)
                : "Trying to restore a tab from an off-the-record tab model.";
        assumeNonNull(mRecentlyClosedBridge);
        mRecentlyClosedBridge.openMostRecentlyClosedEntry(tabModel);
    }

    @Override
    public long getMostRecentClosureTime() {
        assumeNonNull(mRecentlyClosedBridge);
        List<RecentlyClosedEntry> entries =
                mRecentlyClosedBridge.getRecentlyClosedEntries(/* maxEntryCount= */ 1);
        if (entries == null || entries.isEmpty()) return TabModel.INVALID_TIMESTAMP;
        return entries.get(0).getTimestamp();
    }

    @Override
    public @TabDestroyStatus int destroy() {
        if (mTabModelSelectorTabObserver != null) mTabModelSelectorTabObserver.destroy();
        if (mTabModelSelectorTabModelObserver != null) mTabModelSelectorTabModelObserver.destroy();
        mTabsRequestedToShow.clear();
        return super.destroy();
    }

    /**
     * Exposed to allow tests to initialize the selector with different tab models.
     *
     * @param normalModel The normal tab model.
     * @param incognitoModel The incognito tab model.
     */
    public void initializeForTesting(
            TabModelInternal normalModel, IncognitoTabModelInternal incognitoModel) {
        initialize(normalModel, incognitoModel);
    }

    @Override
    public void selectModel(boolean incognito) {
        TabModel oldModel = getCurrentModel();
        super.selectModel(incognito);
        TabModel newModel = getCurrentModel();
        if (oldModel != newModel) {
            TabModelUtils.setIndex(newModel, newModel.index());

            // Make the call to notifyDataSetChanged() after any delayed events
            // have had a chance to fire. Otherwise, this may result in some
            // drawing to occur before animations have a chance to work.
            new Handler()
                    .post(
                            () -> {
                                // The tab model has changed to regular and all the visual
                                // elements wrt regular mode is in-place. We can now signal
                                // the re-auth to hide the dialog.
                                if (mIncognitoReauthDialogDelegate != null
                                        && !newModel.isIncognito()) {
                                    mIncognitoReauthDialogDelegate
                                            .onAfterRegularTabModelChanged();
                                }
                            });
        }
    }

    @Override
    public boolean moveTabToWindow(Tab tab, Activity activity, int newIndex) {
        if (getModel(tab.isIncognito()).getTabById(tab.getId()) != tab) return false;

        int destWindowId = TabWindowManagerSingleton.getInstance().getIdForWindow(activity);
        if (!canMoveToWindow(destWindowId, tab.getProfile())) return false;

        MultiInstanceOrchestratorFactory.getInstance()
                .moveTabsToWindowByIdChecked(
                        destWindowId,
                        Collections.singletonList(tab),
                        newIndex,
                        /* destGroupTabId= */ TabList.INVALID_TAB_INDEX,
                        /* bringToFront= */ false);
        return true;
    }

    @Override
    public boolean moveTabGroupToWindow(
            TabGroupId tabGroupId, Activity activity, int newIndex, boolean isIncognito) {
        TabModel tabModel = getModel(isIncognito);
        if (!tabModel.containsTabGroup(tabGroupId)) return false;

        int destWindowId = TabWindowManagerSingleton.getInstance().getIdForWindow(activity);
        if (!canMoveToWindow(destWindowId, tabModel.getProfile())) return false;

        Tab currentTab = tabModel.getCurrentTabSupplier().get();
        assert currentTab != null;
        Activity currentActivity = ContextUtils.activityFromContext(currentTab.getContext());
        if (currentActivity == null) return false;

        TabGroupMetadata tabGroupMetadata =
                TabGroupMetadataExtractor.extractTabGroupMetadata(
                        tabModel,
                        tabModel.getTabsInGroup(tabGroupId),
                        TabWindowManagerSingleton.getInstance().getIdForWindow(currentActivity),
                        currentTab.getId());
        if (tabGroupMetadata == null) return false;

        MultiInstanceOrchestratorFactory.getInstance()
                .moveTabGroupToWindowByIdChecked(
                        destWindowId, tabGroupMetadata, newIndex, /* bringToFront= */ false);
        return true;
    }

    @Override
    public void detachTabForReparenting(Tab tab) {
        @Nullable Tab splitPartner = tab == getCurrentTab() ? getSplitViewPartner(tab) : null;

        super.detachTabForReparenting(tab);

        // Detaching a tab for reparenting intentionally keeps TabModelObservers silent and does
        // not call requestToShowTab() to sync tabs' visibility.
        //
        // So if the detached tab was the active tab and part of a Split View, we need to hide its
        // partner.
        mTabsRequestedToShow.remove(tab);
        if (splitPartner != null) {
            hideTab(splitPartner, ThumbnailCaptureMode.IMMEDIATE);
        }
    }

    @Override
    public void requestToShowTab(@Nullable Tab tab, @TabSelectionType int type) {
        // Do not show a tab if it is detached from its activity (e.g., parked in
        // AsyncTabParamsManager while a sibling tab is removed), while still allowing attached
        // tabs (such as in Split View tests after enterReparentingMode()) to be shown.
        if (tab != null && tab.isDetachedFromActivity()) {
            tab = null;
        }

        // Determine how to capture thumbnails for tabs that will be hidden below.
        //
        // TODO(dtrainor): Once we figure out why we can't grab a snapshot from the current
        // tab when we have other tabs loading from external apps remove the checks for
        // FROM_EXTERNAL_APP/FROM_NEW.
        @ThumbnailCaptureMode int thumbnailCaptureMode;
        if (tab != null
                && tab.getLaunchType() == TabLaunchType.FROM_EXTERNAL_APP
                && type == TabSelectionType.FROM_NEW) {
            thumbnailCaptureMode = ThumbnailCaptureMode.NONE;
        } else if (tab == null || type == TabSelectionType.FROM_EXIT) {
            thumbnailCaptureMode = ThumbnailCaptureMode.IMMEDIATE;
        } else {
            thumbnailCaptureMode = ThumbnailCaptureMode.DEFERRED;
        }

        // Hide tabs that shouldn't be shown.
        List<Tab> tabsToShow = getAllTabsToShow(tab);
        for (Tab prevTab : new ArrayList<>(mTabsRequestedToShow)) {
            if (!tabsToShow.contains(prevTab)) {
                hideTab(prevTab, thumbnailCaptureMode);
            }
        }

        // Show the requested tabs.
        for (Tab tabToShow : tabsToShow) {
            showTab(tabToShow, type);
        }
    }

    @Override
    public @Nullable Profile getProfile(boolean offTheRecord) {
        ProfileProvider profileProvider = mProfileProviderSupplier.get();
        if (profileProvider == null) return null;
        return offTheRecord
                ? profileProvider.getOffTheRecordProfile()
                : profileProvider.getOriginalProfile();
    }

    private static boolean canMoveToWindow(int destWindowId, @Nullable Profile sourceProfile) {
        if (sourceProfile == null || sourceProfile.shutdownStarted()) return false;
        TabModelSelector destSelector =
                TabWindowManagerSingleton.getInstance().getTabModelSelectorById(destWindowId);
        if (destSelector == null) return false;
        boolean isOffTheRecord = sourceProfile.isOffTheRecord();
        if (destSelector instanceof TabModelSelectorImpl destImpl) {
            @SupportedProfileType int supportedType = destImpl.mSupportedProfileType;
            // Even when sEnforceIncognitoIsolation is disabled (so destModel is not a
            // StubTabModel), ChromeTabbedActivity installs RedirectTabCreator for the unsupported
            // type, which destroys the reparented tab in createNewTabs().
            if ((isOffTheRecord && supportedType == SupportedProfileType.REGULAR)
                    || (!isOffTheRecord && supportedType == SupportedProfileType.OFF_THE_RECORD)) {
                return false;
            }
        }
        TabModel destModel = destSelector.getModel(isOffTheRecord);
        // StubTabModel extends EmptyTabModel, so this covers both isolated stubs and
        // uninitialized or destroyed selectors.
        if (destModel instanceof EmptyTabModel) return false;
        return Objects.equals(destSelector.getProfile(isOffTheRecord), sourceProfile);
    }

    /**
     * Returns all tabs that should be shown together with {@code tab} (including {@code tab} itself
     * and its Split View partner, if any), or an empty list if {@code tab} is {@code null} or
     * detached from its activity. A Split View partner that is detached from its activity is also
     * omitted.
     */
    private List<Tab> getAllTabsToShow(@Nullable Tab tab) {
        if (tab == null || tab.isDetachedFromActivity()) {
            return Collections.emptyList();
        }

        @Nullable Tab partnerTab = getSplitViewPartner(tab);
        return partnerTab == null || partnerTab.isDetachedFromActivity()
                ? List.of(tab)
                : List.of(tab, partnerTab);
    }

    /**
     * Returns the Split View partner of {@code tab}, or {@code null} if {@code tab} is not in a
     * Split View.
     */
    private @Nullable Tab getSplitViewPartner(Tab tab) {
        SplitTabId splitTabId = tab.getSplitTabId();
        if (splitTabId == null) {
            return null;
        }

        TabModel model = getModel(tab.isOffTheRecord());
        SplitTabData splitTabData = model.getSplitTabData(splitTabId);
        if (splitTabData == null) {
            return null;
        }

        assert splitTabData.tabs.size() == 2 && splitTabData.tabs.contains(tab);
        return splitTabData.tabs.get(0) == tab
                ? splitTabData.tabs.get(1)
                : splitTabData.tabs.get(0);
    }

    /**
     * Adds {@code tab} to {@link #mTabsRequestedToShow} and prepares it to be shown via {@link
     * Tab#show(int)}.
     *
     * <p>If {@code tab} is already in {@link #mTabsRequestedToShow} and not hidden, it is reloaded
     * instead of re-shown.
     */
    private void showTab(Tab tab, @TabSelectionType int type) {
        // We hit this case when returning from the tab switcher without a tab switch, or when
        // switching focus between panes of the same Split View.
        if (mTabsRequestedToShow.contains(tab) && !tab.isHidden()) {
            // The current tab might have been killed by the os while in tab switcher.
            tab.loadIfNeeded(/* forceBackingSize= */ false);
            return;
        }

        mTabsRequestedToShow.add(tab);

        // Don't execute the tab display part (Tab#show()) if Chrome has just been sent to
        // background. This avoids unnecessary work (tab restore) and prevents pollution of tab
        // display metrics - see http://crbug.com/41071624. Also avoid showing an Incognito tab
        // while Incognito re-authentication is pending.
        if (type != TabSelectionType.FROM_EXIT && !isIncognitoReauthPending(tab)) {
            tab.show(type);
        }
    }

    /** Removes {@code tab} from {@link #mTabsRequestedToShow} and hides it if it was present. */
    private void hideTab(Tab tab, @ThumbnailCaptureMode int thumbnailCaptureMode) {
        if (!mTabsRequestedToShow.remove(tab)) {
            return;
        }

        if (!tab.isInitialized() || tab.needsReload()) {
            return;
        }

        boolean attached =
                tab.getWebContents() != null
                        && tab.getWebContents().getTopLevelNativeWindow() != null;
        if (!attached) {
            return;
        }

        if (!tab.isClosing() && thumbnailCaptureMode != ThumbnailCaptureMode.NONE) {
            assumeNonNull(mTabContentManager)
                    .cacheTabThumbnail(
                            tab,
                            /* deferUntilNextFrame= */ thumbnailCaptureMode
                                    == ThumbnailCaptureMode.DEFERRED);
        }
        tab.hide(TabHidingType.CHANGED_TABS);
    }

    private boolean isIncognitoReauthPending(Tab tab) {
        return tab.isIncognitoBranded()
                && mIncognitoReauthDialogDelegate != null
                && mIncognitoReauthDialogDelegate.isIncognitoReauthPending();
    }
}
