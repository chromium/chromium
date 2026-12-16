// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Intent;
import android.graphics.Color;
import android.os.Bundle;
import android.os.PersistableBundle;
import android.text.TextUtils;
import android.util.SparseArray;
import android.view.View;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.app.AppCompatActivity;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.IntentUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityUtils;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.ServiceTabLauncher;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.app.tab_activity_glue.ReparentingTask;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.autofill.AutofillClientProviderUtils;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.content.WebContentsFactory;
import org.chromium.chrome.browser.cookies.CookiesFetcher;
import org.chromium.chrome.browser.customtabs.CustomTabCookiesFetcher;
import org.chromium.chrome.browser.customtabs.CustomTabDelegateFactory;
import org.chromium.chrome.browser.customtabs.CustomTabNavigationEventObserver;
import org.chromium.chrome.browser.customtabs.CustomTabObserver;
import org.chromium.chrome.browser.customtabs.CustomTabResumeManager;
import org.chromium.chrome.browser.customtabs.CustomTabTabPersistencePolicy;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.FirstMeaningfulPaintObserver;
import org.chromium.chrome.browser.customtabs.HiddenTabHolder.HiddenTab;
import org.chromium.chrome.browser.customtabs.PageLoadMetricsObserver;
import org.chromium.chrome.browser.customtabs.TwaOfflineDataProvider;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.PauseResumeWithNativeObserver;
import org.chromium.chrome.browser.lifecycle.SaveInstanceStateObserver;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.RedirectHandlerTabHelper;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabAssociatedApp;
import org.chromium.chrome.browser.tab.TabBuilder;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tabmodel.AsyncTabParams;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelInitializer;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.translate.TranslateBridge;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.function.Supplier;

/** Creates a new Tab or retrieves an existing Tab for the CustomTabActivity, and initializes it. */
@NullMarked
public class CustomTabActivityTabController
        implements PauseResumeWithNativeObserver, SaveInstanceStateObserver, Destroyable {
    /**
     * Saved while a switcher-only launch still shows only its {@link AppTabsPlaceholder} tab, so
     * that a recreated activity creates a placeholder again instead of loading the launch URL.
     */
    @VisibleForTesting
    static final String KEY_IS_SWITCHER_ONLY_PLACEHOLDER =
            "org.chromium.chrome.browser.customtabs.content.IS_SWITCHER_ONLY_PLACEHOLDER";

    private final OneshotSupplier<ProfileProvider> mProfileProviderSupplier;
    private final CustomTabDelegateFactory mCustomTabDelegateFactory;
    private final AppCompatActivity mActivity;
    private final BrowserServicesIntentDataProvider mIntentDataProvider;
    private final TabObserverRegistrar mTabObserverRegistrar;
    private final Supplier<@Nullable CompositorViewHolder> mCompositorViewHolder;
    private final CustomTabTabPersistencePolicy mTabPersistencePolicy;
    private final CustomTabActivityTabFactory mTabFactory;
    private final CustomTabObserver mCustomTabObserver;
    private final CustomTabNavigationEventObserver mTabNavigationEventObserver;
    private final ActivityTabProvider mActivityTabProvider;
    private final CustomTabActivityTabProvider mTabProvider;
    private final Supplier<@Nullable Bundle> mSavedInstanceStateSupplier;
    private final ActivityWindowAndroid mWindowAndroid;
    private final TabModelInitializer mTabModelInitializer;
    private final SessionStateCryptor mSessionStateCryptor;

    @Nullable private final SessionHolder mSession;
    private final Intent mIntent;
    @Nullable private final CustomTabResumeManager mResumeManager;
    @MonotonicNonNull private CookiesFetcher mCookiesFetcher;
    private @Nullable TabObserver mClientDataHeaderObserver;
    private @Nullable Tab mEarlyCreatedTab;
    private @Nullable TabObserver mEarlyTabObserver;
    private boolean mIsEarlyTabRemoved;
    private boolean mTabsRetainedOnFinish;
    private final CallbackController mCallbackController = new CallbackController();

    public CustomTabActivityTabController(
            AppCompatActivity activity,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            CustomTabDelegateFactory customTabDelegateFactory,
            BrowserServicesIntentDataProvider intentDataProvider,
            TabObserverRegistrar tabObserverRegistrar,
            Supplier<@Nullable CompositorViewHolder> compositorViewHolder,
            CustomTabTabPersistencePolicy tabPersistencePolicy,
            CustomTabActivityTabFactory tabFactory,
            CustomTabObserver customTabObserver,
            CustomTabNavigationEventObserver tabNavigationEventObserver,
            ActivityTabProvider activityTabProvider,
            CustomTabActivityTabProvider tabProvider,
            Supplier<@Nullable Bundle> savedInstanceStateSupplier,
            ActivityWindowAndroid windowAndroid,
            TabModelInitializer tabModelInitializer,
            SessionStateCryptor sessionStateCryptor,
            ActivityLifecycleDispatcher lifecycleDispatcher,
            @Nullable CustomTabResumeManager resumeManager) {
        mActivity = activity;
        mProfileProviderSupplier = profileProviderSupplier;
        mCustomTabDelegateFactory = customTabDelegateFactory;
        mIntentDataProvider = intentDataProvider;
        mTabObserverRegistrar = tabObserverRegistrar;
        mCompositorViewHolder = compositorViewHolder;
        mTabPersistencePolicy = tabPersistencePolicy;
        mTabFactory = tabFactory;
        mCustomTabObserver = customTabObserver;
        mTabNavigationEventObserver = tabNavigationEventObserver;
        mActivityTabProvider = activityTabProvider;
        mTabProvider = tabProvider;
        mSavedInstanceStateSupplier = savedInstanceStateSupplier;
        mWindowAndroid = windowAndroid;
        mTabModelInitializer = tabModelInitializer;
        mSessionStateCryptor = sessionStateCryptor;

        mSession = mIntentDataProvider.getSession();
        mIntent = assertNonNull(mIntentDataProvider.getIntent());
        mResumeManager = resumeManager;

        lifecycleDispatcher.register(this);
    }

    /**
     * @return whether allocating a child connection is needed during native initialization.
     */
    public boolean shouldAllocateChildConnection() {
        if (isSwitcherOnlyLaunch()) return false;
        boolean hasSpeculated = !TextUtils.isEmpty(mTabProvider.getSpeculatedUrl());
        int mode = mTabProvider.getInitialTabCreationMode();
        if (mode == TabCreationMode.EARLY || mode == TabCreationMode.HIDDEN) return false;
        if (hasSpeculated) return false;
        var profileProvider = mProfileProviderSupplier.get();
        if (profileProvider == null) return true;
        Profile profile =
                ProfileProvider.getOrCreateProfile(
                        profileProvider, mIntentDataProvider.isOffTheRecord());
        return !WarmupManager.getInstance()
                .hasSpareTab(profile, mIntentDataProvider.hasTargetNetwork());
    }

    public void detachAndStartReparenting(
            Intent intent, @Nullable Bundle startActivityOptions, Runnable finishCallback) {
        Tab tab = mTabProvider.getTab();
        if (tab == null) {
            assert false;
            return;
        }

        if (getTabModelSelector().getCurrentModel().getCount() <= 1) {
            mTabProvider.removeTab();
        }

        ReparentingTask.from(tab).begin(mActivity, intent, startActivityOptions, finishCallback);
    }

    /**
     * Closes the current tab. This doesn't necessarily lead to closing the entire activity, in case
     * links with target="_blank" were followed. See the comment to {@link
     * CustomTabActivityTabProvider.Observer#onAllTabsClosed}.
     */
    public void closeTab() {
        TabModel model = mTabFactory.getTabModelSelector().getCurrentModel();
        Tab currentTab = mTabProvider.getTab();
        assert currentTab != null;
        model.getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTab(currentTab).allowUndo(false).build(),
                        /* allowDialog= */ false);
    }

    public boolean onlyOneTabRemaining() {
        TabModel model = mTabFactory.getTabModelSelector().getCurrentModel();
        return model.getCount() == 1;
    }

    /**
     * Returns the number of tabs in the current model.
     *
     * @return The number of tabs.
     */
    public int getTabCount() {
        TabModel model = mTabFactory.getTabModelSelector().getCurrentModel();
        return model.getCount();
    }

    /**
     * Checks if the current tab contains unload events and if so it opens the dialog to ask the
     * user before closing the tab.
     *
     * @return Whether we ran the unload events or not.
     */
    public boolean dispatchBeforeUnloadIfNeeded() {
        Tab currentTab = mTabProvider.getTab();
        assert currentTab != null;
        if (currentTab.getWebContents() != null
                && currentTab.getWebContents().needToFireBeforeUnloadOrUnloadEvents()) {
            currentTab.getWebContents().dispatchBeforeUnload(false);
            return true;
        }
        return false;
    }

    public void closeAndForgetTab() {
        TabClosureParams params = TabClosureParams.closeAllTabs().uponExit(true).build();
        TabModelSelector selector = mTabFactory.getTabModelSelector();
        selector.getModel(false).getTabRemover().closeTabs(params, /* allowDialog= */ false);
        selector.getModel(true).getTabRemover().closeTabs(params, /* allowDialog= */ false);
        mTabFactory.getTabModelOrchestrator().clearCurrentWindow();
        mTabPersistencePolicy.deleteMetadataStateFileAsync();
    }

    public void retainTabsOnFinish() {
        if (mTabsRetainedOnFinish) return;
        mTabsRetainedOnFinish = true;
        boolean hasSelector = false;
        try {
            TabModelSelector selector = mTabFactory.getTabModelSelectorIfInitialized();
            if (selector == null) {
                return;
            }
            hasSelector = true;
            if (!selector.isTabStateInitialized()) {
                mTabPersistencePolicy.retireMetadataStateFileAsync();
                return;
            }
            TabModel regularModel = selector.getModel(/* incognito= */ false);
            closePlaceholderTabs(regularModel);
            if (regularModel.getCount() == 0) {
                mTabFactory.getTabModelOrchestrator().clearCurrentWindow();
                mTabPersistencePolicy.deleteMetadataStateFileAsync();
                return;
            }
            saveState();
            mTabPersistencePolicy.retireMetadataStateFileAsync();
        } finally {
            if (hasSelector) {
                // Drain in-flight SaveTabTasks and detach observers before releasing the
                // orchestrator so background writes cannot race with a replacement Custom Tab or
                // re-create an active metadata file that won't be retired.
                mTabFactory.getTabModelOrchestrator().destroyTabPersistentStore();
            }
            mTabFactory.releaseAppTabModelOrchestrator();
        }
    }

    /**
     * Closes any {@link AppTabsPlaceholder} tabs in this activity's regular {@link TabModel}. Safe
     * to call before tab state is initialized.
     */
    public void closePlaceholderTabs() {
        TabModelSelector selector = mTabFactory.getTabModelSelectorIfInitialized();
        if (selector == null || !selector.isTabStateInitialized()) {
            return;
        }
        closePlaceholderTabs(selector.getModel(/* incognito= */ false));
    }

    private void closePlaceholderTabs(TabModel regularModel) {
        List<Tab> placeholders = null;
        for (Tab tab : regularModel) {
            if (AppTabsPlaceholder.is(tab)) {
                if (placeholders == null) {
                    placeholders = new ArrayList<>();
                }
                placeholders.add(tab);
            }
        }
        if (placeholders == null) return;
        for (Tab tab : placeholders) {
            if (mClientDataHeaderObserver != null) {
                tab.removeObserver(mClientDataHeaderObserver);
            }
            // Remove managed observers before closing so CustomTabObserver#onDestroyed() does not
            // tear down shared activity observer state while another real tab is active.
            mTabObserverRegistrar.removeObserversForTab(tab);
        }
        regularModel
                .getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTabs(placeholders)
                                .allowUndo(false)
                                .saveToTabRestoreService(false)
                                .allowUnloadHandlers(false)
                                .build(),
                        /* allowDialog= */ false);
    }

    public void saveState() {
        if (hasOnlyPlaceholderTabs()) return;
        TabModelOrchestrator tabModelOrchestrator = mTabFactory.getTabModelOrchestrator();
        assumeNonNull(tabModelOrchestrator);
        tabModelOrchestrator.saveState();
    }

    private boolean hasOnlyPlaceholderTabs() {
        if (mIntentDataProvider.isOffTheRecord()) return false;
        TabModelSelector selector = mTabFactory.getTabModelSelectorIfInitialized();
        if (selector == null || !selector.isTabStateInitialized()) return false;
        TabModel regularModel = selector.getModel(/* incognito= */ false);
        boolean hasPlaceholder = false;
        for (Tab tab : regularModel) {
            if (!AppTabsPlaceholder.is(tab)) return false;
            hasPlaceholder = true;
        }
        return hasPlaceholder;
    }

    public TabModelSelector getTabModelSelector() {
        return mTabFactory.getTabModelSelector();
    }

    public @Nullable TabModelSelector getTabModelSelectorIfInitialized() {
        return mTabFactory.getTabModelSelectorIfInitialized();
    }

    /**
     * Switches {@code tab} to the foreground within this activity's regular {@link TabModel}.
     *
     * @param tab A live tab already owned by this activity's regular {@link TabModel}.
     */
    public void selectTab(Tab tab) {
        TabModel regularModel = mTabFactory.getTabModelSelector().getModel(/* incognito= */ false);
        int index = regularModel.indexOf(tab);
        if (index != TabModel.INVALID_TAB_INDEX && regularModel.index() != index) {
            regularModel.setIndex(index, TabSelectionType.FROM_USER);
            closePlaceholderTabs(regularModel);
            saveState();
        }
    }

    /**
     * Detaches {@code tabs} from this activity without destroying them so they can be moved to
     * another Custom Tab activity.
     *
     * <p>Callers must mark this activity as finishing with {@link
     * CustomTabActivityNavigationController.FinishReason#REPARENTING} before invoking this method
     * so clearing the active tab does not trigger a non-reparenting finish.
     */
    public void detachTabsForMove(List<Tab> tabs) {
        if (tabs.isEmpty()) return;
        TabModelSelector selector = mTabFactory.getTabModelSelector();
        selector.enterReparentingMode();
        for (Tab tab : tabs) {
            if (mClientDataHeaderObserver != null) {
                tab.removeObserver(mClientDataHeaderObserver);
            }
            mTabObserverRegistrar.removeObserversForTab(tab);
            if (!tab.isHidden()) {
                tab.hide(TabHidingType.CHANGED_TABS);
            }
            selector.detachTabForReparenting(tab);
            ReparentingTask.from(tab).detach();
            if (mTabProvider.getTab() == tab) {
                mTabProvider.removeTab();
            }
        }
        mCustomTabObserver.destroy();
    }

    /**
     * Attaches detached {@link Tab}s moved from another Custom Tab activity, adds them to this
     * activity's regular {@link TabModel} in order, brings {@code selectedTab} to the foreground,
     * and saves state.
     *
     * @param tabs The detached tabs from the source activity, in their original model order.
     * @param selectedTab The tab within {@code tabs} to select and show in the foreground.
     */
    public void adoptReparentedTabs(List<Tab> tabs, Tab selectedTab) {
        assert tabs.contains(selectedTab);
        Set<@TabId Integer> movedTabIds = new HashSet<>(tabs.size());
        for (Tab tab : tabs) {
            movedTabIds.add(tab.getId());
        }

        mTabObserverRegistrar.registerTabObserver(mCustomTabObserver);
        mTabObserverRegistrar.registerTabObserver(mTabNavigationEventObserver);
        TabModel regularModel = mTabFactory.getTabModelSelector().getModel(/* incognito= */ false);

        for (Tab tab : tabs) {
            ReparentingTask.from(tab)
                    .finish(
                            mCompositorViewHolder.get(),
                            mWindowAndroid,
                            mCustomTabDelegateFactory,
                            /* finalizeCallback= */ null);
            // Preserve opener relationships between tabs moved together so back navigation from a
            // child tab (e.g. an auth popup) returns to its opener, while clearing any stale
            // parentId pointing outside the moved set.
            @TabId int parentId = tab.getParentId();
            if (parentId != Tab.INVALID_TAB_ID
                    && (parentId == tab.getId() || !movedTabIds.contains(parentId))) {
                tab.setParentId(Tab.INVALID_TAB_ID);
            }
            registerClientDataHeaderObserver(tab);
            mCustomTabObserver.setLongPressLinkSelectText(tab, mIntentDataProvider.isAuthTab());
            regularModel.addTab(
                    tab,
                    regularModel.getCount(),
                    TabLaunchType.FROM_REPARENTING_BACKGROUND,
                    TabCreationState.LIVE_IN_BACKGROUND);
            TabStateAttributes.setDirty(tab);
        }

        int selectedIndex = regularModel.indexOf(selectedTab);
        if (selectedIndex != TabModel.INVALID_TAB_INDEX && regularModel.index() != selectedIndex) {
            regularModel.setIndex(selectedIndex, TabSelectionType.FROM_USER);
        }
        closePlaceholderTabs(regularModel);
        if (!mIntentDataProvider.isWebappOrWebApkActivity()) {
            requestFocus(selectedTab);
        }
        saveState();
    }

    /**
     * Restores a frozen app {@link Tab} from pre-loaded {@code tabState} (or {@code fallbackUrl})
     * into this activity's regular {@link TabModel}, brings it to the foreground, and persists the
     * updated activity metadata.
     *
     * @param tabId The ID of the persisted {@link Tab}.
     * @param tabState Deserialized {@link TabState} loaded on a background thread, or {@code null}.
     * @param fallbackUrl URL from {@code tab_state_app} used if {@code tabState} cannot be
     *     restored.
     * @param clientPackageName Verified client package name to associate with the restored tab.
     * @return The restored {@link Tab}, or {@code null} if restoration could not proceed.
     */
    public @Nullable Tab restoreFrozenAppTab(
            @TabId int tabId,
            @Nullable TabState tabState,
            @Nullable String fallbackUrl,
            @Nullable String clientPackageName) {
        if (mIntentDataProvider.isOffTheRecord()) {
            return null;
        }
        ProfileProvider profileProvider = mProfileProviderSupplier.get();
        if (profileProvider == null) {
            return null;
        }
        Profile profile = profileProvider.getOriginalProfile();
        if (profile.shutdownStarted()) {
            return null;
        }

        TabModel regularModel = mTabFactory.getTabModelSelector().getModel(/* incognito= */ false);
        if (regularModel.getTabById(tabId) != null) {
            return null;
        }

        boolean hasRestorableTabState =
                tabState != null
                        && tabState.contentsState != null
                        && tabState.contentsState.getMetadata() != null;
        if (!hasRestorableTabState && TextUtils.isEmpty(fallbackUrl)) {
            return null;
        }

        Tab tab =
                createRestoredAppTab(
                        profile,
                        tabId,
                        hasRestorableTabState ? tabState : null,
                        fallbackUrl,
                        /* deferContentView= */ ChromeFeatureList.sLoadAllTabsAtStartup.isEnabled(),
                        clientPackageName);

        // Clear any stale opener relationship so Back treats the restored tab as an independent
        // app tab rather than a child of an unrelated tab in this TabModel.
        tab.setParentId(Tab.INVALID_TAB_ID);
        // Re-apply clientPackageName after TabImpl#initialize() may have overwritten it with
        // tabState.openerAppId (setPreInitializeAction() sets it first so
        // CustomTabNavigationDelegate sees it during initialize() when deferContentView is true).
        if (clientPackageName != null) {
            TabAssociatedApp.from(tab).setAppId(clientPackageName);
        }
        // Mark dirty before addTab()/setIndex(), because setIndex() triggers
        // TabImpl#restoreIfNeeded() which sets isBeingRestored() and causes TabStateAttributes to
        // ignore subsequent setDirty() calls for FROZEN_ON_RESTORE tabs.
        TabStateAttributes.setDirty(tab);

        mTabObserverRegistrar.registerTabObserver(mCustomTabObserver);
        mTabObserverRegistrar.registerTabObserver(mTabNavigationEventObserver);
        registerClientDataHeaderObserver(tab);
        mCustomTabObserver.setLongPressLinkSelectText(tab, mIntentDataProvider.isAuthTab());

        @TabCreationState
        int creationState =
                hasRestorableTabState
                        ? TabCreationState.FROZEN_ON_RESTORE
                        : TabCreationState.FROZEN_FOR_LAZY_LOAD;
        regularModel.addTab(
                tab, regularModel.getCount(), TabLaunchType.FROM_RESTORE, creationState);
        int tabIndex = regularModel.indexOf(tab);
        if (tabIndex != TabModel.INVALID_TAB_INDEX && regularModel.index() != tabIndex) {
            regularModel.setIndex(tabIndex, TabSelectionType.FROM_USER);
        }
        closePlaceholderTabs(regularModel);
        if (!mIntentDataProvider.isWebappOrWebApkActivity()) {
            requestFocus(tab);
        }
        saveState();
        return tab;
    }

    @VisibleForTesting
    Tab createRestoredAppTab(
            Profile profile,
            @TabId int tabId,
            @Nullable TabState tabState,
            @Nullable String fallbackUrl,
            boolean deferContentView,
            @Nullable String clientPackageName) {
        TabBuilder builder;
        if (tabState != null && tabState.contentsState != null) {
            if (!TextUtils.isEmpty(fallbackUrl)) {
                tabState.contentsState.setFallbackUrlForRestorationFailure(fallbackUrl);
            }
            builder = TabBuilder.createFromFrozenState(profile).setTabState(tabState);
        } else {
            builder =
                    TabBuilder.createForLazyLoad(
                                    profile,
                                    new LoadUrlParams(assertNonNull(fallbackUrl)),
                                    /* title= */ null)
                            .setLaunchType(TabLaunchType.FROM_RESTORE);
        }
        builder.setContentViewDeferred(deferContentView)
                .setId(tabId)
                .setWindow(mWindowAndroid)
                .setDelegateFactory(mCustomTabDelegateFactory)
                .setInitiallyHidden(true);
        if (clientPackageName != null) {
            String appId = clientPackageName;
            builder.setPreInitializeAction(
                    preInitTab -> TabAssociatedApp.from(preInitTab).setAppId(appId));
        }
        return builder.build();
    }

    public void setUpInitialTab(@Nullable Tab hiddenTab) {
        if ((mSavedInstanceStateSupplier.get() == null
                        && CustomTabsConnection.getInstance().hasWarmUpBeenFinished())
                || checkIfTabReparentingParamsExistForIntent(mIntent)) {
            mTabModelInitializer.initializeTabModels();

            Tab earlyCreatedTab;
            if (hiddenTab == null) {
                earlyCreatedTab = createTab();
                mTabProvider.setInitialTab(
                        earlyCreatedTab,
                        getTabCreationMode(earlyCreatedTab, TabCreationMode.EARLY));
            } else {
                // A speculated hidden tab is never a reparented tab, so clear any stale
                // EXTRA_SKIP_LOAD_ON_REPARENTING to make sure the initial URL still loads.
                IntentUtils.safeRemoveExtra(mIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING);
                mTabProvider.setInitialTab(hiddenTab, TabCreationMode.HIDDEN);
                initializeTab(hiddenTab, /* isHiddenTab= */ true, /* isBackgroundTab= */ false);
                earlyCreatedTab = hiddenTab;
            }
            observeEarlyTab(earlyCreatedTab);
        }
    }

    private void observeEarlyTab(Tab earlyCreatedTab) {
        mEarlyCreatedTab = earlyCreatedTab;
        mEarlyTabObserver =
                new TabObserver() {
                    @Override
                    public void onActivityAttachmentChanged(
                            Tab tab, @Nullable WindowAndroid window) {
                        if (window == null) {
                            handleEarlyTabRemoved(tab);
                        }
                    }

                    @Override
                    public void onDestroyed(Tab tab) {
                        handleEarlyTabRemoved(tab);
                    }
                };
        earlyCreatedTab.addObserver(mEarlyTabObserver);
    }

    private void removeEarlyTabObserver() {
        if (mEarlyCreatedTab != null && mEarlyTabObserver != null) {
            mEarlyCreatedTab.removeObserver(mEarlyTabObserver);
        }
        mEarlyCreatedTab = null;
        mEarlyTabObserver = null;
    }

    /**
     * Cleans up observers and detaches an early-created tab from {@link mTabProvider} as soon as it
     * is detached or destroyed before native tab-model initialization completes.
     *
     * <p>Immediate cleanup prevents {@code BaseCustomTabActivity#destroyTabModels()} from
     * destroying a reparented tab, prevents CCT observers from leaking onto the live Chrome tab,
     * keeps {@code AllTabObserver} add/remove ordering intact, and finishes the now-empty activity
     * via {@code onAllTabsClosed()}.
     */
    private void handleEarlyTabRemoved(Tab tab) {
        removeEarlyTabObserver();
        if (mClientDataHeaderObserver != null) {
            tab.removeObserver(mClientDataHeaderObserver);
        }
        mTabObserverRegistrar.removeObserversForTab(tab);
        mCustomTabObserver.destroy();
        mIsEarlyTabRemoved = true;
        if (mTabProvider.getTab() == tab) {
            mTabProvider.removeTab();
        }
    }

    @EnsuresNonNull("mCookiesFetcher")
    private void ensureCookiesFetcher() {
        if (mCookiesFetcher != null) return;
        ProfileProvider profileProvider = mProfileProviderSupplier.get();
        assumeNonNull(profileProvider);
        mCookiesFetcher =
                new CustomTabCookiesFetcher(
                        profileProvider, mSessionStateCryptor, mActivity.getTaskId());
    }

    @Override
    public void onPauseWithNative() {
        if (mIntentDataProvider.isOffTheRecord()) {
            ensureCookiesFetcher();
            mCookiesFetcher.persistCookies();
        }
    }

    @Override
    public void onResumeWithNative() {}

    @Override
    public void onSaveInstanceState(Bundle outState) {
        // Before the initial tab is created, keep the mode this activity was started in.
        boolean isSwitcherOnlyPlaceholder =
                mTabProvider.getInitialTabCreationMode() == TabCreationMode.NONE
                        ? isSwitcherOnlyLaunch()
                        : AppTabsPlaceholder.is(mTabProvider.getTab());
        if (isSwitcherOnlyPlaceholder) {
            outState.putBoolean(KEY_IS_SWITCHER_ONLY_PLACEHOLDER, true);
        }
    }

    @Override
    public void onSaveInstanceState(Bundle outState, PersistableBundle outPersistentState) {}

    // Intentionally not using lifecycle.DestroyObserver because that is notified after the tab
    // models have been destroyed and that would result in the Profile destruction triggering
    // the deletion of any saved Cookie state.
    @Override
    @SuppressWarnings("NullAway")
    public void destroy() {
        removeEarlyTabObserver();
        mCallbackController.destroy();
        if (mCookiesFetcher != null) {
            mCookiesFetcher.destroy();
            mCookiesFetcher = null;
        }
    }

    void setCookiesFetcherForTesting(CookiesFetcher cookiesFetcher) {
        mCookiesFetcher = cookiesFetcher;
    }

    public void finishNativeInitialization() {
        // If extra headers have been passed, cancel any current speculation, as
        // speculation doesn't support extra headers.
        if (IntentHandler.getExtraHeadersFromIntent(mIntent) != null) {
            CustomTabsConnection.getInstance().cancelSpeculation(mSession);
        }

        // Ensure OTR cookies are restored before attempting to restore / create the initial tab.
        // This logic does not need to happen on pre-warm starts because those instances are never
        // resuming a previously killed task, which are the only instances where restoring cookie
        // state is needed. It is also skipped when the activity is recreated while the process
        // stays alive (e.g. a move to another display): the OTR profile survives and still holds
        // the cookies, and creating the tab synchronously lets the rest of startup see it.
        boolean hadCipherData =
                mSessionStateCryptor.restoreFromBundle(mSavedInstanceStateSupplier.get());
        if (hadCipherData
                && mIntentDataProvider.isOffTheRecord()
                && !isOffTheRecordProfileUsedByTabAwaitingReparenting()) {
            // Ensure the Profile has been created.
            ProfileProvider profileProvider = mProfileProviderSupplier.get();
            assumeNonNull(profileProvider);
            profileProvider.getOrCreateOffTheRecordProfile();
            ensureCookiesFetcher();
            mCookiesFetcher.restoreCookies(
                    mCallbackController.makeCancelable(this::finishTabInitializationPostNative));
        } else {
            finishTabInitializationPostNative();
        }
    }

    /**
     * Returns true if a tab that is waiting to be reparented uses this Custom Tab's off-the-record
     * profile. The profile and its cookies then survived the recreation, so the cookies do not need
     * to be restored from disk.
     *
     * <p>A tab waits for reparenting only when Chrome recreates the activity itself. When Android
     * recreates it, this returns false and the cookies are restored although the profile survived.
     * Checking for the saved profile before startup creates it would avoid that.
     */
    private boolean isOffTheRecordProfileUsedByTabAwaitingReparenting() {
        ProfileProvider profileProvider = mProfileProviderSupplier.get();
        assumeNonNull(profileProvider);
        Profile profile = profileProvider.getOffTheRecordProfile(/* createIfNeeded= */ false);
        if (profile == null) return false;

        SparseArray<AsyncTabParams> params =
                AsyncTabParamsManagerSingleton.getInstance().getAsyncTabParams();
        for (int i = 0; i < params.size(); i++) {
            Tab tab = params.valueAt(i).getTabToReparent();
            if (tab != null && tab.getProfile() == profile) return true;
        }
        return false;
    }

    private void finishTabInitializationPostNative() {
        TabModelOrchestrator tabModelOrchestrator = mTabFactory.getTabModelOrchestrator();
        assumeNonNull(tabModelOrchestrator);
        TabModelSelectorBase tabModelSelector = tabModelOrchestrator.getTabModelSelector();
        assumeNonNull(tabModelSelector);

        if (mIsEarlyTabRemoved) {
            tabModelSelector.markTabStateInitialized();
            return;
        }

        Tab earlyCreatedTab = mTabProvider.getTab();
        // Fallback guard in case the early-created tab was destroyed or reparented before native
        // initialization completed without firing our temporary observer first.
        if (earlyCreatedTab != null
                && (earlyCreatedTab.isDestroyed()
                        || earlyCreatedTab.isDetachedFromActivity()
                        || earlyCreatedTab.getWindowAndroid() != mWindowAndroid)) {
            handleEarlyTabRemoved(earlyCreatedTab);
            tabModelSelector.markTabStateInitialized();
            return;
        }

        TabModel tabModel = tabModelSelector.getModel(mIntentDataProvider.isOffTheRecord());
        // Register here as well as in addTabNavigationObservers so hidden-tab handoffs (which skip
        // addTabNavigationObservers) and restored tabs stay observed on the activity registrar.
        mTabObserverRegistrar.registerTabObserver(
                RealtimeEngagementSignalObserver.ScrollState.getPauseStateTabObserver());
        tabModel.addObserver(mTabObserverRegistrar);

        finalizeCreatingTab(tabModelOrchestrator, tabModel);
        removeEarlyTabObserver();
        Tab tab = mTabProvider.getTab();
        assert tab != null;
        assert mTabProvider.getInitialTabCreationMode() != TabCreationMode.NONE;

        // Put Sync in the correct state by calling tab state initialized. crbug.com/40454188.
        tabModelSelector.markTabStateInitialized();

        // Notify ServiceTabLauncher if this is an asynchronous tab launch.
        if (mIntent.hasExtra(ServiceTabLauncher.LAUNCH_REQUEST_ID_EXTRA)) {
            ServiceTabLauncher.onWebContentsForRequestAvailable(
                    mIntent.getIntExtra(ServiceTabLauncher.LAUNCH_REQUEST_ID_EXTRA, 0),
                    tab.getWebContents());
        }

        updateEngagementSignalsHandler();

        // We may have tried to close the tab before native initialization completed (in the case of
        // a pre-render or early navigation).
        if (tab.didCloseWhileDetached()) {
            tabModelSelector.closeTab(
                    TabClosureParams.closeTab(tab).allowUndo(/* allowUndo= */ false).build());
        }
    }

    // Creates the tab on native init, if it hasn't been created yet, and does all the additional
    // initialization steps necessary at this stage.
    private void finalizeCreatingTab(TabModelOrchestrator tabModelOrchestrator, TabModel tabModel) {
        Tab earlyCreatedTab = mTabProvider.getTab();

        Tab tab = earlyCreatedTab;
        @TabCreationMode int mode = mTabProvider.getInitialTabCreationMode();

        Tab restoredTab = tryRestoringTab(tabModelOrchestrator);
        if (restoredTab != null) {
            assert earlyCreatedTab == null
                    : "Shouldn't create a new tab when there's one to restore";
            tab = restoredTab;
            mode = TabCreationMode.RESTORED;
        }

        if (tab == null) {
            // No tab was restored or created early, creating a new tab.
            tab = createTab();
            mode = getTabCreationMode(tab, TabCreationMode.DEFAULT);
        }

        assert tab != null;

        if (shouldAddTabToModel(mode, tab, restoredTab, tabModel)) {
            tabModel.addTab(tab, 0, tab.getLaunchType(), TabCreationState.LIVE_IN_FOREGROUND);
        }

        if (tab != earlyCreatedTab) {
            mTabProvider.setInitialTab(tab, mode);
        } // else we've already set the initial tab.

        // Listen to tab swapping and closing.
        mActivityTabProvider.asObservable().addSyncObserverAndPostIfNonNull(mTabProvider::swapTab);
    }

    private @Nullable Tab tryRestoringTab(TabModelOrchestrator tabModelOrchestrator) {
        if (mSavedInstanceStateSupplier.get() == null) return null;
        if (isSwitcherOnlyLaunch()) {
            // A switcher-only launch recreated while still showing only its placeholder has no real
            // tab to restore. Discard any persisted metadata so we create a fresh placeholder tab.
            tabModelOrchestrator.clearCurrentWindow();
            mTabPersistencePolicy.deleteMetadataStateFileAsync();
            return null;
        }

        // An in-process recreation reparents the live tab through AsyncTabParamsManager without
        // reading its encrypted TabState file, so it can be restored before SessionStateCryptor has
        // lazily generated a key.
        boolean hadCipherData =
                mSessionStateCryptor.restoreFromBundle(mSavedInstanceStateSupplier.get());
        if (!hadCipherData
                && mIntentDataProvider.isOffTheRecord()
                && !isOffTheRecordProfileUsedByTabAwaitingReparenting()) {
            return null;
        }

        tabModelOrchestrator.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false, null);
        tabModelOrchestrator.restoreTabs(true);
        Tab tab = tabModelOrchestrator.getCurrentTab();
        TabModelSelectorBase tabModelSelector = tabModelOrchestrator.getTabModelSelector();
        if (tabModelSelector != null) {
            TabModel tabModel = tabModelSelector.getModel(mIntentDataProvider.isOffTheRecord());
            for (Tab restoredTab : tabModel) {
                if (restoredTab != tab) {
                    initializeTab(
                            restoredTab, /* isHiddenTab= */ false, /* isBackgroundTab= */ true);
                }
            }
        }
        if (tab != null) {
            initializeTab(tab, /* isHiddenTab= */ false, /* isBackgroundTab= */ false);
        }
        return tab;
    }

    /** Encapsulates CustomTabsConnection#takeHiddenTab() with additional initialization logic. */
    public static @Nullable HiddenTab takeHiddenTab(
            BrowserServicesIntentDataProvider intentDataProvider) {
        if (AsyncTabParamsManagerSingleton.getInstance()
                .hasParamsWithTabToReparent(
                        IntentHandler.getTabId(intentDataProvider.getIntent()))) {
            return null;
        }
        String url = intentDataProvider.getUrlToLoad();
        assumeNonNull(url);
        SessionHolder token = intentDataProvider.getSession();
        HiddenTab hiddenTab =
                CustomTabsConnection.getInstance().takeHiddenTab(token, url, intentDataProvider);
        if (hiddenTab == null) return null;
        String appId = CustomTabsConnection.getInstance().getClientPackageNameForSession(token);
        assumeNonNull(appId);
        TabAssociatedApp.from(hiddenTab.tab).setAppId(appId);

        return hiddenTab;
    }

    private Tab createTab() {
        WarmupManager warmupManager = WarmupManager.getInstance();
        ProfileProvider profileProvider = mProfileProviderSupplier.get();
        assumeNonNull(profileProvider);
        Profile profile =
                ProfileProvider.getOrCreateProfile(
                        profileProvider, mIntentDataProvider.isOffTheRecord());
        boolean needsShow = false;
        Tab tab;
        if (checkIfTabReparentingParamsExistForIntent(mIntent)) {
            CustomTabResumeManager.clearResumptionExtras(mIntentDataProvider);
            int reparentingTabIdFromIntent = IntentHandler.getTabId(mIntent);
            AsyncTabParams params =
                    AsyncTabParamsManagerSingleton.getInstance().remove(reparentingTabIdFromIntent);
            tab = params.getTabToReparent();
            assert tab != null;
            ReparentingTask.from(tab)
                    .finish(
                            /* compositorViewHolder= */ null,
                            mWindowAndroid,
                            mCustomTabDelegateFactory,
                            params.getFinalizeCallback());
        } else {
            // Clear any stale EXTRA_SKIP_LOAD_ON_REPARENTING (e.g. when a task is cold-relaunched
            // from Android Recents after the process was killed) so a newly created tab still
            // loads its initial URL.
            IntentUtils.safeRemoveExtra(mIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING);

            // mSession (and thus appId) can be null when CustomTabActivity is launched
            // programmatically for popup windows (e.g. extension WebAuthFlow).
            String appId =
                    CustomTabsConnection.getInstance().getClientPackageNameForSession(mSession);
            if (isSwitcherOnlyLaunch()) {
                // The Tab Switcher opens instead of the launch URL, so create a lightweight
                // placeholder without spinning up a renderer or consuming WarmupManager's spare
                // tab.
                WebContents webContents =
                        WebContentsFactory.createWebContents(
                                profile,
                                /* initiallyHidden= */ true,
                                /* initializeRenderer= */ false);
                Callback<Tab> tabCallback =
                        preInitTab -> {
                            if (appId != null) {
                                TabAssociatedApp.from(preInitTab).setAppId(appId);
                            }
                        };
                tab = mTabFactory.createTab(webContents, mCustomTabDelegateFactory, tabCallback);
                AppTabsPlaceholder.mark(tab);
            } else {
                Tab restoredTab = maybeRestoreTab(profile, appId);
                if (restoredTab != null) {
                    tab = restoredTab;
                } else if (warmupManager.hasSpareTab(
                        profile, mIntentDataProvider.hasTargetNetwork())) {
                    // Start hidden as Tab needs to be shown after observers are attached.
                    boolean startHidden = true;
                    tab =
                            warmupManager.takeSpareTab(
                                    profile, startHidden, TabLaunchType.FROM_EXTERNAL_APP);
                    needsShow = startHidden;
                    if (appId != null) {
                        TabAssociatedApp.from(tab).setAppId(appId);
                    }
                    ReparentingTask.from(tab)
                            .finish(
                                    /* compositorViewHolder= */ null,
                                    mWindowAndroid,
                                    mCustomTabDelegateFactory,
                                    /* finalizeCallback= */ null);
                } else {
                    WebContents webContents =
                            WebContentsFactory.createWebContentsWithWarmRenderer(
                                    profile,
                                    /* initiallyHidden= */ false,
                                    AutofillClientProviderUtils.isPlatformAutofillEnabledForProfile(
                                            profile),
                                    mIntentDataProvider.getTargetNetwork());
                    Callback<Tab> tabCallback =
                            preInitTab -> {
                                if (appId != null) {
                                    TabAssociatedApp.from(preInitTab).setAppId(appId);
                                }
                            };
                    tab =
                            mTabFactory.createTab(
                                    webContents, mCustomTabDelegateFactory, tabCallback);
                }
            }
        }

        initializeTab(tab, /* isHiddenTab= */ false, /* isBackgroundTab= */ false);

        if (needsShow) {
            tab.show(TabSelectionType.FROM_NEW);
        }

        if (!AppTabsPlaceholder.is(tab) && mIntentDataProvider.getTranslateLanguage() != null) {
            TranslateBridge.setPredefinedTargetLanguage(
                    tab,
                    mIntentDataProvider.getTranslateLanguage(),
                    mIntentDataProvider.shouldAutoTranslate());
        }

        return tab;
    }

    private boolean hasParentInTabModel(Tab tab) {
        if (tab.getParentId() == Tab.INVALID_TAB_ID) return false;

        TabModel tabModel =
                mTabFactory.getTabModelSelector().getModel(mIntentDataProvider.isOffTheRecord());
        return tabModel.getTabById(tab.getParentId()) != null;
    }

    private void initializeTab(Tab tab, boolean isHiddenTab, boolean isBackgroundTab) {
        if (!AppTabsPlaceholder.is(tab)) {
            registerTabIfResumptionEnabled(tab);
        }
        // TODO(pkotwicz): Determine whether these should be done for webapps.
        if (!mIntentDataProvider.isWebappOrWebApkActivity()) {
            if (!hasParentInTabModel(tab)) {
                updateIntentInTab(tab, /* isCustomTab= */ true);
            }
            if (!isBackgroundTab) {
                requestFocus(tab);
            }
        }

        if (mIntentDataProvider.isTrustedWebActivity()
                && TwaOfflineDataProvider.from(tab) == null) {
            String urlToLoad = mIntentDataProvider.getUrlToLoad();
            String clientPackageName = mIntentDataProvider.getClientPackageName();
            assert urlToLoad != null;
            assert clientPackageName != null;
            TwaOfflineDataProvider.createFor(
                    tab,
                    urlToLoad,
                    mIntentDataProvider.getTrustedWebActivityAdditionalOrigins(),
                    clientPackageName);
        }

        registerClientDataHeaderObserver(tab);

        if (isHiddenTab) {
            AsyncTabParams params =
                    AsyncTabParamsManagerSingleton.getInstance().remove(tab.getId());
            ReparentingTask.from(tab)
                    .finish(
                            /* compositorViewHolder= */ null,
                            mWindowAndroid,
                            mCustomTabDelegateFactory,
                            (params == null ? null : params.getFinalizeCallback()));
        } else {
            addTabNavigationObservers(
                    mTabObserverRegistrar,
                    mCustomTabObserver,
                    mTabNavigationEventObserver,
                    tab,
                    mSession);
        }

        prepareTabBackground(tab);
        mCustomTabObserver.setLongPressLinkSelectText(tab, mIntentDataProvider.isAuthTab());
    }

    private void registerClientDataHeaderObserver(Tab tab) {
        if (tab.isOffTheRecord() || mSession == null) return;
        if (mClientDataHeaderObserver == null) {
            mClientDataHeaderObserver =
                    new TabObserver() {
                        @Override
                        public void onContentChanged(Tab observedTab) {
                            if (observedTab.getWebContents() != null) {
                                CustomTabsConnection.getInstance()
                                        .setClientDataHeaderForNewTab(
                                                mSession, observedTab.getWebContents());
                            }
                        }
                    };
        }
        tab.addObserver(mClientDataHeaderObserver);
        mClientDataHeaderObserver.onContentChanged(tab);
    }

    public static void addTabNavigationObservers(
            TabObserverRegistrar registrar,
            CustomTabObserver customTabObserver,
            CustomTabNavigationEventObserver customTabNavigationEventObserver,
            Tab tab,
            @Nullable SessionHolder token) {
        registrar.registerTabObserver(customTabObserver);
        registrar.registerTabObserver(customTabNavigationEventObserver);
        registrar.registerTabObserver(
                RealtimeEngagementSignalObserver.ScrollState.getPauseStateTabObserver());
        if (token != null) {
            registrar.registerPageLoadMetricsObserver(new PageLoadMetricsObserver(token, tab));
        }
        registrar.registerPageLoadMetricsObserver(
                new FirstMeaningfulPaintObserver(customTabObserver, tab));

        // Immediately add the observer to PageLoadMetrics to catch early events that may
        // be generated in the middle of tab initialization.
        registrar.addObserversForTab(tab);
        RealtimeEngagementSignalObserver.ScrollState.ensurePauseStateInitialized(tab);
    }

    public void registerTabObserver(TabObserver observer) {
        mTabObserverRegistrar.registerTabObserver(observer);
    }

    public void registerActivityTabObserver(TabObserverRegistrar.CustomTabTabObserver observer) {
        mTabObserverRegistrar.registerActivityTabObserver(observer);
    }

    public void unregisterActivityTabObserver(TabObserverRegistrar.CustomTabTabObserver observer) {
        mTabObserverRegistrar.unregisterActivityTabObserver(observer);
    }

    /** Sets the initial background color for the Tab, shown before the page content is ready. */
    private void prepareTabBackground(final Tab tab) {
        if (!mIntentDataProvider.isTrustedIntent()) return;

        @ColorInt
        int backgroundColor = mIntentDataProvider.getColorProvider().getInitialBackgroundColor();
        if (backgroundColor == Color.TRANSPARENT) return;

        // Set the background color once the tab view is created.
        runWhenTabViewAvailable(
                tab, tabView -> applyInitialTabBackground(tab, tabView, backgroundColor));
    }

    private void applyInitialTabBackground(Tab tab, View tabView, @ColorInt int backgroundColor) {
        tabView.setBackgroundColor(backgroundColor);

        // Unset the background when the page has rendered.
        TabObserver mediaObserver =
                new TabObserver() {
                    private boolean mCleared;
                    private boolean mRedrawRequested;

                    private void clearBackground(Tab observedTab) {
                        if (mCleared) return;
                        mCleared = true;
                        observedTab.removeObserver(this);
                        tabView.setBackgroundResource(0);
                    }

                    @Override
                    public void didFirstVisuallyNonEmptyPaint(final Tab tab) {
                        if (mCleared || mRedrawRequested) return;
                        mRedrawRequested = true;

                        Runnable finishedCallback =
                                () ->
                                        ThreadUtils.runOnUiThread(
                                                () -> {
                                                    if (tab.isInitialized()
                                                            && !ActivityUtils
                                                                    .isActivityFinishingOrDestroyed(
                                                                            mActivity)) {
                                                        clearBackground(tab);
                                                    } else if (!mCleared) {
                                                        mCleared = true;
                                                        tab.removeObserver(this);
                                                    }
                                                });
                        // Blink has rendered the page by this point, but we need to wait for the
                        // compositor frame swap to avoid flash of white content.
                        CompositorViewHolder compositorViewHolder = mCompositorViewHolder.get();
                        if (compositorViewHolder == null) {
                            finishedCallback.run();
                            return;
                        }
                        compositorViewHolder
                                .getCompositorView()
                                .surfaceRedrawNeededAsync(finishedCallback);
                    }

                    @Override
                    public void onActivityAttachmentChanged(
                            Tab tab, @Nullable WindowAndroid window) {
                        if (window == null) {
                            clearBackground(tab);
                        }
                    }

                    @Override
                    public void onDestroyed(Tab tab) {
                        if (mCleared) return;
                        mCleared = true;
                        tab.removeObserver(this);
                    }
                };

        tab.addObserver(mediaObserver);
    }

    public void updateEngagementSignalsHandler() {
        var handler = CustomTabsConnection.getInstance().getEngagementSignalsHandler(mSession);
        if (handler == null) return;
        handler.setTabObserverRegistrar(mTabObserverRegistrar);
    }

    private boolean checkIfTabReparentingParamsExistForIntent(Intent intent) {
        // This condition should be true iff the Activity has been recreated. If the Activity has
        // been recreated, we should ignore the Tab ID provided in the Intent -- the Tab will be
        // restored using a different mechanism triggered by {@link
        // ChromeActivity#performOnConfigurationChanged}. See crbug.com/448865648.
        if (mSavedInstanceStateSupplier.get() != null) {
            return false;
        }

        return AsyncTabParamsManagerSingleton.getInstance()
                .hasParamsWithTabToReparent(IntentHandler.getTabId(intent));
    }

    /**
     * Returns whether this activity was started by a switcher-only launch, which opens the Tab
     * Switcher instead of loading the launch URL. A recreated activity stays switcher-only only if
     * it still showed just its placeholder tab when it was saved.
     */
    private boolean isSwitcherOnlyLaunch() {
        if (!mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()) return false;
        Bundle savedInstanceState = mSavedInstanceStateSupplier.get();
        return savedInstanceState == null
                || savedInstanceState.getBoolean(KEY_IS_SWITCHER_ONLY_PLACEHOLDER, false);
    }

    @VisibleForTesting
    void updateIntentInTab(Tab tab, boolean isCustomTab) {
        assert isCustomTab;
        RedirectHandlerTabHelper.updateIntentInTab(tab, mIntent, isCustomTab);
    }

    private void registerTabIfResumptionEnabled(Tab tab) {
        if (mResumeManager != null) {
            mResumeManager.registerTabIfResumptionEnabled(tab);
        }
    }

    private @TabCreationMode int getTabCreationMode(Tab tab, @TabCreationMode int fallbackMode) {
        return mResumeManager != null
                ? mResumeManager.getTabCreationMode(tab, fallbackMode)
                : fallbackMode;
    }

    private boolean shouldAddTabToModel(
            @TabCreationMode int mode, Tab tab, @Nullable Tab restoredTab, TabModel tabModel) {
        return mResumeManager != null
                ? mResumeManager.shouldAddTabToModel(mode, tab, restoredTab, tabModel)
                : mode != TabCreationMode.RESTORED;
    }

    private @Nullable Tab maybeRestoreTab(Profile profile, @Nullable String appId) {
        if (mResumeManager != null && appId != null) {
            return mResumeManager.maybeRestoreTab(
                    mSessionStateCryptor,
                    profile,
                    mTabFactory.getTabModelSelector(),
                    mIntentDataProvider.isOffTheRecord(),
                    mWindowAndroid,
                    mCustomTabDelegateFactory,
                    appId);
        }
        return null;
    }

    private void requestFocus(Tab tab) {
        if (mResumeManager != null) {
            mResumeManager.requestFocus(tab);
            return;
        }
        runWhenTabViewAvailable(tab, View::requestFocus);
    }

    /**
     * Runs {@code action} with the tab's view immediately if it exists, otherwise once the content
     * is (re)created. The view is null while the tab's NativePage is frozen (e.g. a restored PDF
     * CCT). The action is dropped if the tab is detached (via {@link
     * TabObserver#onActivityAttachmentChanged}) or destroyed first. See crbug.com/568278676.
     */
    private static void runWhenTabViewAvailable(Tab tab, Callback<View> action) {
        View tabView = tab.getView();
        if (tabView != null) {
            action.onResult(tabView);
            return;
        }
        tab.addObserver(
                new TabObserver() {
                    @Override
                    public void onContentChanged(Tab tab) {
                        View view = tab.getView();
                        if (view == null) return;
                        tab.removeObserver(this);
                        action.onResult(view);
                    }

                    @Override
                    public void onDestroyed(Tab tab) {
                        tab.removeObserver(this);
                    }
                });
    }
}
