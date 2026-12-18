// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;

import org.jni_zero.JniPtr;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridge;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDestroyStatus;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.ClosedTab;
import org.chromium.components.tabs.TabStripCollection;
import org.chromium.content_public.browser.LoadUrlParams;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Objects;

/** Implement methods shared across the different model implementations. */
@NullMarked
public abstract class TabModelSelectorBase
        implements TabModelSelector, IncognitoTabModelObserver, TabModelDelegate {
    private static final int MODEL_NOT_FOUND = -1;

    /**
     * Elements in {@link mTabModels} should be kept in sync with elements in {@link
     * mTabModelInternals}. These could be the same list; however, the casting of {@code
     * (List<TabModel>)(List<? extends TabModel>) mTabModelInternals} is potentially dangerous and
     * could crash at runtime if the list were mutated or cast with the wrong type.
     */
    private final List<TabModel> mTabModels = new ArrayList<>();

    private final List<TabModelInternal> mTabModelInternals = new ArrayList<>();
    private @Nullable IncognitoTabModel mIncognitoTabModel;

    private final SettableMonotonicObservableSupplier<TabModel> mTabModelSupplier =
            ObservableSuppliers.createMonotonic();
    private final NullableObservableSupplier<Tab> mCurrentTabSupplier;
    private final NonNullObservableSupplier<List<Tab>> mForegroundTabsSupplier;
    private final NonNullObservableSupplier<Integer> mCurrentModelTabCountSupplier;

    private final ObserverList<TabModelSelectorObserver> mObservers = new ObserverList<>();
    private final ObserverList<IncognitoTabModelObserver> mIncognitoObservers =
            new ObserverList<>();

    private final TabCreatorManager mTabCreatorManager;

    private final Callback<TabModel> mIncognitoReauthDialogDelegateCallback;

    private final ArrayList<TabModelObserver> mPendingObservers = new ArrayList<>();

    protected @Nullable IncognitoReauthDialogDelegate mIncognitoReauthDialogDelegate;
    protected @Nullable RecentlyClosedBridge mRecentlyClosedBridge;

    private ProfileManager.@Nullable Observer mProfileObserver;
    private boolean mTabStateInitialized;
    private boolean mStartIncognito;
    private boolean mReparentingInProgress;

    protected TabModelSelectorBase(TabCreatorManager tabCreatorManager, boolean startIncognito) {
        mTabCreatorManager = tabCreatorManager;
        mStartIncognito = startIncognito;
        // Notify the re-auth code first so we show the re-auth dialog first.
        mIncognitoReauthDialogDelegateCallback =
                (tabModel) -> {
                    if (mIncognitoReauthDialogDelegate != null && tabModel.isIncognito()) {
                        mIncognitoReauthDialogDelegate.onBeforeIncognitoTabModelSelected();
                    }
                };
        mTabModelSupplier.addSyncObserverAndPostIfNonNull(mIncognitoReauthDialogDelegateCallback);
        mCurrentTabSupplier =
                mTabModelSupplier.createTransitiveNullable(TabModel::getCurrentTabSupplier);
        mForegroundTabsSupplier =
                mTabModelSupplier.createTransitiveNonNull(
                        Collections.emptyList(), TabModel::getForegroundTabsSupplier);
        mCurrentModelTabCountSupplier =
                mTabModelSupplier.createTransitiveNonNull(0, TabModel::getTabCountSupplier);
    }

    // Do not use @Initializer. Not called immediately after constructor.
    protected final void initialize(
            TabModelInternal normalModel, IncognitoTabModelInternal incognitoModel) {
        // Only normal and incognito supported for now.
        assert mTabModelInternals.isEmpty();

        mTabModelInternals.add(normalModel);
        mTabModelInternals.add(incognitoModel);
        mTabModels.addAll(mTabModelInternals);
        mIncognitoTabModel = incognitoModel;
        int activeModelIndex = getModelIndex(mStartIncognito);
        assert activeModelIndex != MODEL_NOT_FOUND;

        // Register pending observers now that the models exist.
        for (TabModelObserver observer : mPendingObservers) {
            for (TabModelInternal tabModel : mTabModelInternals) {
                tabModel.addObserver(observer);
            }
        }
        mPendingObservers.clear();
        mPendingObservers.trimToSize();

        mIncognitoTabModel.addIncognitoObserver(this);

        if (shouldActivateModelOnInit()) {
            incognitoModel.setActive(mStartIncognito);
            normalModel.setActive(!mStartIncognito);
        }
        mTabModelSupplier.set(mTabModelInternals.get(activeModelIndex));
    }

    /** Returns whether {@link #initialize} should mark the starting {@link TabModel} active. */
    protected boolean shouldActivateModelOnInit() {
        return true;
    }

    /**
     * Should be called once the native library is loaded so that the actual internals of this class
     * can be initialized.
     *
     * @param tabContentProvider A {@link TabContentManager} instance.
     */
    public void onNativeLibraryReady(TabContentManager tabContentProvider) {}

    @Override
    public void selectModel(boolean incognito) {
        if (mTabModelInternals.isEmpty()) {
            mStartIncognito = incognito;
            return;
        }
        int newIndex = getModelIndex(incognito);
        assert newIndex != MODEL_NOT_FOUND;
        if (mTabModelInternals.get(newIndex) == mTabModelSupplier.get()) return;

        TabModelInternal newModel = mTabModelInternals.get(newIndex);
        TabModelInternal previousModel = (TabModelInternal) assumeNonNull(mTabModelSupplier.get());

        previousModel.notifyWillActiveStateChange(/* active= */ false);
        newModel.notifyWillActiveStateChange(/* active= */ true);

        previousModel.setActive(false);
        newModel.setActive(true);
        mTabModelSupplier.set(newModel);

        previousModel.notifyDidActiveStateChange(/* active= */ false);
        newModel.notifyDidActiveStateChange(/* active= */ true);
    }

    @Override
    public @Nullable Tab getCurrentTab() {
        // TODO(crbug.com/40287823): Migrate this to use mCurrentTabSupplier.get(). Presently, a
        // large number of tests depend on using this from a non-UI thread.
        return TabModelUtils.getCurrentTab(getCurrentModel());
    }

    @Override
    public int getCurrentTabId() {
        Tab tab = getCurrentTab();
        return tab != null ? tab.getId() : Tab.INVALID_TAB_ID;
    }

    @Override
    public @Nullable TabModel getModelForTabId(int id) {
        for (int i = 0; i < mTabModelInternals.size(); i++) {
            TabModel model = mTabModelInternals.get(i);
            if (model.getTabById(id) != null || model.isClosurePending(id)) {
                return model;
            }
        }
        return null;
    }

    @Override
    public TabModel getCurrentModel() {
        if (mTabModelInternals.isEmpty()) return EmptyTabModel.getInstance(false);
        return assumeNonNull(mTabModelSupplier.get());
    }

    @Override
    public MonotonicObservableSupplier<TabModel> getCurrentTabModelSupplier() {
        return mTabModelSupplier;
    }

    @Override
    public NullableObservableSupplier<Tab> getCurrentTabSupplier() {
        return mCurrentTabSupplier;
    }

    @Override
    public NonNullObservableSupplier<List<Tab>> getForegroundTabsSupplier() {
        return mForegroundTabsSupplier;
    }

    @Override
    public NonNullObservableSupplier<Integer> getCurrentModelTabCountSupplier() {
        return mCurrentModelTabCountSupplier;
    }

    @Override
    public TabModel getModel(boolean incognito) {
        int index = getModelIndex(incognito);
        if (index == MODEL_NOT_FOUND) return EmptyTabModel.getInstance(false);
        return mTabModelInternals.get(index);
    }

    private int getModelIndex(boolean incognito) {
        for (int i = 0; i < mTabModelInternals.size(); i++) {
            if (incognito == mTabModelInternals.get(i).isIncognito()) return i;
        }
        return MODEL_NOT_FOUND;
    }

    @Override
    public boolean isIncognitoSelected() {
        if (mTabModelInternals.isEmpty()) return mStartIncognito;
        return getCurrentModel().isIncognito();
    }

    @Override
    public boolean isIncognitoBrandedModelSelected() {
        if (mTabModelInternals.isEmpty()) return mStartIncognito;
        return getCurrentModel().isIncognitoBranded();
    }

    @Override
    public boolean isOffTheRecordModelSelected() {
        if (mTabModelInternals.isEmpty()) return mStartIncognito;
        return getCurrentModel().isOffTheRecord();
    }

    @Override
    public List<TabModel> getModels() {
        return mTabModels;
    }

    @Override
    public TabCreatorManager getTabCreatorManager() {
        return mTabCreatorManager;
    }

    @Override
    public @Nullable Tab openNewTab(
            LoadUrlParams loadUrlParams,
            @TabLaunchType int type,
            @Nullable Tab parent,
            boolean incognito) {
        return mTabCreatorManager
                .getTabCreator(incognito)
                .createNewTab(loadUrlParams, type, parent);
    }

    @Override
    public void closeTab(TabClosureParams tabClosureParams) {
        if (tabClosureParams.tabs == null
                || tabClosureParams.tabs.size() != 1
                || tabClosureParams.tabCloseType != TabCloseType.SINGLE) {
            assert false : "Invalid tab closure params received for closeTab.";
            return;
        }
        Tab tab = tabClosureParams.tabs.get(0);
        boolean isClosing = tab.isClosing() && !tab.isDestroyed();
        for (int i = 0; i < getModels().size(); i++) {
            TabModel model = mTabModelInternals.get(i);
            if (isClosing) {
                // If the tab is closing and not destroyed it should be in the comprehensive model
                // of one of the tab models. Find its model and commit the tab closure.
                TabList comprehensiveModel = model.getComprehensiveModel();
                if (comprehensiveModel.indexOf(tab) > TabList.INVALID_TAB_INDEX) {
                    model.commitTabClosure(tab.getId());
                    return;
                }
            } else if (model.indexOf(tab) > TabList.INVALID_TAB_INDEX) {
                model.getTabRemover().closeTabs(tabClosureParams, /* allowDialog= */ false);
                return;
            }
        }

        // In case the tab needs to be closed while a reparenting task is executing. This could be
        // the case for navigations progressing while the tab is being moved between web clients.
        if (tab.isDetachedFromActivity()) {
            tab.setDidCloseWhileDetached();
            return;
        }

        if (getModels().isEmpty()) {
            // Tab may be destroyed here via Tab#destroy(). It is skipped for now
            // to examine its potential side effect on crbug.com/325558929.
            return;
        } else {
            assert false
                    : "Tried to close a tab that is not in any model!"
                            + " Activity class name "
                            + getTabActivityName(tab)
                            + " Is closing "
                            + tab.isClosing()
                            + " Is destroyed "
                            + tab.isDestroyed()
                            + " Is detached "
                            + tab.isDetachedFromActivity();
        }
    }

    private String getTabActivityName(Tab tab) {
        if (tab.getWindowAndroid() == null) return "unknown";
        Activity activity =
                ContextUtils.activityFromContext(tab.getWindowAndroid().getContext().get());
        return activity == null ? "unknown" : activity.getClass().getName();
    }

    @Override
    public void commitAllTabClosures() {
        for (int i = 0; i < mTabModelInternals.size(); i++) {
            mTabModelInternals.get(i).commitAllTabClosures();
        }
    }

    @Override
    public @Nullable Tab getTabById(int id) {
        for (int i = 0; i < getModels().size(); i++) {
            Tab tab = mTabModelInternals.get(i).getTabById(id);
            if (tab != null) return tab;
        }
        return null;
    }

    @Override
    public int getTotalTabCount() {
        int count = 0;
        for (int i = 0; i < getModels().size(); i++) {
            count += mTabModelInternals.get(i).getCount();
        }
        return count;
    }

    @Override
    public int getTotalPinnedTabCount() {
        int count = 0;
        for (int i = 0; i < getModels().size(); i++) {
            count += mTabModelInternals.get(i).getPinnedTabsCount();
        }
        return count;
    }

    @Override
    public void addObserver(TabModelSelectorObserver observer) {
        mObservers.addObserver(observer);
    }

    @Override
    public void removeObserver(TabModelSelectorObserver observer) {
        mObservers.removeObserver(observer);
    }

    /** Marks the task state being initialized and notifies observers. */
    public void markTabStateInitialized() {
        if (mTabStateInitialized) return;
        mTabStateInitialized = true;
        for (TabModelSelectorObserver listener : mObservers) listener.onTabStateInitialized();
    }

    @Override
    public boolean isTabStateInitialized() {
        return mTabStateInitialized;
    }

    @Override
    public int[] restoreForUndo(
            TabModel tabModel, @TabRestoreEntryId int entryId, List<ClosedTab> tabs) {
        assert tabModel == getModel(/* incognito= */ false)
                : "Trying to restore a tab from an off-the-record tab model.";
        int tabCount = tabs.size();
        if (mRecentlyClosedBridge != null) {
            int[] tabIds = new int[tabCount];
            int[] indices = new int[tabCount];
            boolean[] pinned = new boolean[tabCount];
            for (int i = 0; i < tabCount; i++) {
                ClosedTab tab = tabs.get(i);
                tabIds[i] = tab.id;
                indices[i] = tab.modelIndex;
                pinned[i] = tab.pinned;
            }
            int[] restoredIds =
                    mRecentlyClosedBridge.restoreForUndo(
                            tabModel, entryId, tabIds, indices, pinned);
            if (restoredIds.length == tabCount) {
                return restoredIds;
            }
        }
        // A missing bridge or empty result means the entry no longer exists or the service is
        // unavailable.
        int[] invalidTabIds = new int[tabCount];
        Arrays.fill(invalidTabIds, Tab.INVALID_TAB_ID);
        return invalidTabIds;
    }

    /**
     * Initializes {@link #mRecentlyClosedBridge} for {@code profile} and destroys it if {@code
     * profile} is destroyed before this selector.
     */
    protected void initRecentlyClosedBridge(Profile profile) {
        if (profile.shutdownStarted()) return;
        assert mRecentlyClosedBridge == null && mProfileObserver == null;
        mRecentlyClosedBridge = new RecentlyClosedBridge(profile, this);
        mProfileObserver =
                new ProfileManager.Observer() {
                    @Override
                    public void onProfileAdded(Profile addedProfile) {}

                    @Override
                    public void onProfileDestroyed(Profile destroyedProfile) {
                        if (destroyedProfile == profile) {
                            destroyRecentlyClosedBridge();
                        }
                    }
                };
        ProfileManager.addObserver(mProfileObserver);
    }

    private void destroyRecentlyClosedBridge() {
        if (mProfileObserver != null) {
            ProfileManager.removeObserver(mProfileObserver);
            mProfileObserver = null;
        }
        if (mRecentlyClosedBridge != null) {
            mRecentlyClosedBridge.destroy();
            mRecentlyClosedBridge = null;
        }
    }

    /**
     * Sets the {@link RecentlyClosedBridge} used to restore closed tabs, which is otherwise created
     * in {@link #onNativeLibraryReady}.
     *
     * @param recentlyClosedBridge The bridge to use.
     */
    void setRecentlyClosedBridgeForTesting(RecentlyClosedBridge recentlyClosedBridge) {
        assert mRecentlyClosedBridge == null;
        mRecentlyClosedBridge = recentlyClosedBridge;
    }

    @Override
    public @TabDestroyStatus int destroy() {
        for (TabModelSelectorObserver listener : mObservers) listener.onDestroyed();
        mTabModelSupplier.removeObserver(mIncognitoReauthDialogDelegateCallback);

        mPendingObservers.clear();

        destroyRecentlyClosedBridge();
        if (mIncognitoTabModel != null) {
            mIncognitoTabModel.removeIncognitoObserver(this);
        }
        @TabDestroyStatus int status = TabDestroyStatus.NO_SHUTDOWN;
        for (int i = 0; i < getModels().size(); i++) {
            @TabDestroyStatus int modelStatus = mTabModelInternals.get(i).destroy();
            if (modelStatus == TabDestroyStatus.SLOW_SHUTDOWN) {
                status = TabDestroyStatus.SLOW_SHUTDOWN;
            } else if (modelStatus == TabDestroyStatus.FAST_SHUTDOWN
                    && status != TabDestroyStatus.SLOW_SHUTDOWN) {
                status = TabDestroyStatus.FAST_SHUTDOWN;
            }
        }
        mTabModelInternals.clear();
        mTabModels.clear();
        return status;
    }

    @Override
    public void enterReparentingMode() {
        mReparentingInProgress = true;
    }

    @Override
    public boolean isReparentingInProgress() {
        return mReparentingInProgress;
    }

    @Override
    public void detachTabForReparenting(Tab tab) {
        assert mReparentingInProgress;
        int index = getModelIndex(tab.isIncognito());
        if (index == MODEL_NOT_FOUND) return;
        mTabModelInternals.get(index).detachTabForReparenting(tab);
    }

    @Override
    public void addIncognitoTabModelObserver(IncognitoTabModelObserver incognitoObserver) {
        mIncognitoObservers.addObserver(incognitoObserver);
    }

    @Override
    public void removeIncognitoTabModelObserver(IncognitoTabModelObserver incognitoObserver) {
        mIncognitoObservers.removeObserver(incognitoObserver);
    }

    @Override
    public void wasFirstTabCreated() {
        for (IncognitoTabModelObserver observer : mIncognitoObservers) {
            observer.wasFirstTabCreated();
        }
    }

    @Override
    public void didBecomeEmpty() {
        for (IncognitoTabModelObserver observer : mIncognitoObservers) {
            observer.didBecomeEmpty();
        }
    }

    @Override
    public void setIncognitoReauthDialogDelegate(
            IncognitoReauthDialogDelegate incognitoReauthDialogDelegate) {
        mIncognitoReauthDialogDelegate = incognitoReauthDialogDelegate;
    }

    @Override
    public @Nullable TabModel getTabModelForTabStripCollection(
            JniPtr<TabStripCollection> tabStripCollection) {
        for (TabModel tabModel : getModels()) {
            JniPtr<TabStripCollection> modelCollection = tabModel.getTabStripCollection();
            if (!Objects.equals(modelCollection, tabStripCollection)) continue;
            return tabModel;
        }
        return null;
    }

    @Override
    public void addObserverToAllModels(TabModelObserver observer) {
        if (mTabModelInternals.isEmpty()) {
            mPendingObservers.add(observer);
            return;
        }

        for (TabModelInternal tabModel : mTabModelInternals) {
            tabModel.addObserver(observer);
        }
    }

    @Override
    public void removeObserverFromAllModels(TabModelObserver observer) {
        if (mTabModelInternals.isEmpty() && !mPendingObservers.isEmpty()) {
            mPendingObservers.remove(observer);
            return;
        }

        for (TabModelInternal tabModel : mTabModelInternals) {
            tabModel.removeObserver(observer);
        }
    }
}
