// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.mockingDetails;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.os.Bundle;
import android.os.Looper;
import android.os.StrictMode;
import android.text.TextUtils;
import android.util.SparseBooleanArray;
import android.util.SparseIntArray;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.ArgumentMatcher;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Shadows;

import org.chromium.base.TriState;
import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.BackgroundOnlyAsyncTask;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.task.TaskRunner;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.BackgroundPoolTab;
import org.chromium.chrome.browser.actor.BackgroundTabPool;
import org.chromium.chrome.browser.actor.BackgroundTabPoolManager;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabIdManager;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateAttributes.DirtinessState;
import org.chromium.chrome.browser.tab.TabStateAttributesRegistry;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tabmodel.TabPersistentStore.ActiveTabState;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl.TabRestoreDetails;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl.TabRestoreMethod;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelMetadata;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelSelectorMetadata;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager.TabStateRestoreMethod;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.GURL;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for the tab persistent store logic. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabPersistentStoreUnitTest {
    private static final @TabId int RESTORE_TAB_ID_1 = 31;
    private static final @TabId int RESTORE_TAB_ID_2 = 32;
    private static final @TabId int RESTORE_TAB_ID_3 = 33;

    private static final String REGULAR_TAB_STRING_1 = "https://foo.com/";
    private static final String INCOGNITO_TAB_STRING_1 = "https://bar.com/";
    private static final String INCOGNITO_TAB_STRING_2 = "https://baz.com/";
    private static final String RESTORE_TAB_STRING_1 = "https://qux.com/";
    private static final String RESTORE_TAB_STRING_2 = "https://quux.com/";
    private static final String RESTORE_TAB_STRING_3 = "https://quuz.com/";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public TemporaryFolder mTemporaryFolder = new TemporaryFolder();

    @Mock private TabPersistencePolicy mPersistencePolicy;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModelInternal mNormalTabModel;
    @Mock private TabModelInternal mIncognitoTabModel;
    @Mock private TabModelSelector mOtherTabModelSelector;
    @Mock private TabModelInternal mOtherNormalTabModel;
    @Mock private TabModelInternal mOtherIncognitoTabModel;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private TabCreator mNormalTabCreator;
    @Mock private TabCreator mIncognitoTabCreator;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private SequencedTaskRunner mSequencedTaskRunner;
    @Mock private Tab mTab;
    @Mock private Tab mTab2;
    @Mock private Profile mProfile;
    @Mock private BackgroundTabPool mBackgroundTabPool;

    @Captor private ArgumentCaptor<TabModelObserver> mTabModelObserverCaptor;

    private TabPersistentStoreImpl mPersistentStore;
    private SessionStateCryptor mSessionStateCryptor;

    @Before
    public void setUp() {
        when(mIncognitoTabModel.isIncognito()).thenReturn(true);
        when(mIncognitoTabModel.iterator()).thenAnswer(inv -> Collections.emptyList().iterator());
        when(mNormalTabModel.iterator()).thenAnswer(inv -> Collections.emptyList().iterator());
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.createMonotonic(mNormalTabModel));
        when(mNormalTabModel.getProfile()).thenReturn(mProfile);
        when(mProfile.isOffTheRecord()).thenReturn(false);

        when(mTabCreatorManager.getTabCreator(false)).thenReturn(mNormalTabCreator);
        when(mTabCreatorManager.getTabCreator(true)).thenReturn(mIncognitoTabCreator);

        when(mPersistencePolicy.getMetadataFileName())
                .thenReturn(TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "state_files_yay");
        when(mPersistencePolicy.getOrCreateStateDirectory()).thenReturn(mTemporaryFolder.getRoot());
        when(mPersistencePolicy.isMergeInProgress()).thenReturn(false);
        when(mPersistencePolicy.performInitialization(any(TaskRunner.class))).thenReturn(false);

        mSessionStateCryptor = new SessionStateCryptor();
        NotificationProxyUtils.setNotificationEnabledForTest(true);
    }

    @After
    public void tearDown() throws Exception {
        NotificationProxyUtils.setNotificationEnabledForTest(null);
        BackgroundTabPoolManager.resetForTesting();
        // Flush pending PersistentStore tasks.
        final AtomicBoolean flushed = new AtomicBoolean(false);
        if (mPersistentStore != null) {
            SequencedTaskRunner runner = mPersistentStore.getTaskRunnerForTesting();
            if (!mockingDetails(runner).isMock()) {
                runner.execute(() -> flushed.set(true));
                RobolectricUtil.runAllBackgroundAndUi();
                assertThat(flushed.get()).isTrue();
            }
        }
        AsyncTabParamsManagerSingleton.getInstance().getAsyncTabParams().clear();
        TabStateExtractor.resetTabStatesForTesting();
        TabStateDirectory.resetTabbedModeStateDirectoryForTesting();
        TabIdManager.resetInstanceForTesting();
    }

    @Test
    @Feature("TabPersistentStore")
    public void testNtpSaveBehavior() {
        when(mNormalTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);
        when(mIncognitoTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true) {
                    @Override
                    protected void saveNextTab() {
                        // Intentionally ignore to avoid triggering async task creation.
                    }
                };

        Tab emptyNtpTab = mock(Tab.class);
        UserDataHost emptyNtpTabUserDataHost = new UserDataHost();
        when(emptyNtpTab.getUserDataHost()).thenReturn(emptyNtpTabUserDataHost);
        TabStateAttributesRegistry.createAttributesForTab(
                emptyNtpTab, TabPersistentStoreImpl.class, TabCreationState.FROZEN_ON_RESTORE);
        when(emptyNtpTab.getUrl()).thenReturn(new GURL(getOriginalNativeNtpUrl()));
        TabStateAttributesRegistry.getAttributesFor(emptyNtpTab, TabPersistentStoreImpl.class)
                .setStateForTesting(DirtinessState.DIRTY);

        mPersistentStore.addTabToSaveQueue(emptyNtpTab);
        assertTrue(mPersistentStore.isTabPendingSave(emptyNtpTab));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testNotActiveEmptyNtpNotIgnoredDuringRestore() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        LoadUrlParamsUrlMatcher paramsMatcher =
                new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl());
        Tab emptyNtp = mock(Tab.class);
        when(mNormalTabCreator.createNewTab(
                        argThat(paramsMatcher), eq(TabLaunchType.FROM_RESTORE), isNull()))
                .thenReturn(emptyNtp);

        TabRestoreDetails emptyNtpDetails =
                new TabRestoreDetails(1, 0, TriState.FALSE, getOriginalNativeNtpUrl(), false);
        mPersistentStore.restoreTab(emptyNtpDetails, null, false);

        verify(mNormalTabCreator)
                .createNewTab(
                        argThat(new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl())),
                        eq(TabLaunchType.FROM_RESTORE),
                        isNull(),
                        eq(0));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testActiveEmptyNtpNotIgnoredDuringRestore() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        LoadUrlParamsUrlMatcher paramsMatcher =
                new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl());
        Tab emptyNtp = mock(Tab.class);
        when(mNormalTabCreator.createNewTab(
                        argThat(paramsMatcher), eq(TabLaunchType.FROM_RESTORE), isNull()))
                .thenReturn(emptyNtp);

        TabRestoreDetails emptyNtpDetails =
                new TabRestoreDetails(1, 0, TriState.FALSE, getOriginalNativeNtpUrl(), false);
        mPersistentStore.restoreTab(emptyNtpDetails, null, true);

        verify(mNormalTabCreator)
                .createNewTab(
                        argThat(new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl())),
                        eq(TabLaunchType.FROM_RESTORE),
                        isNull(),
                        eq(0));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testNtpFromMergeWithNoStateNotIgnoredDuringMerge() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        LoadUrlParamsUrlMatcher paramsMatcher =
                new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl());
        Tab emptyNtp = mock(Tab.class);
        when(mNormalTabCreator.createNewTab(
                        argThat(paramsMatcher), eq(TabLaunchType.FROM_RESTORE), isNull()))
                .thenReturn(emptyNtp);

        TabRestoreDetails emptyNtpDetails =
                new TabRestoreDetails(1, 0, TriState.FALSE, getOriginalNativeNtpUrl(), true);
        mPersistentStore.restoreTab(emptyNtpDetails, null, false);
        verify(mNormalTabCreator)
                .createNewTab(
                        argThat(new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl())),
                        eq(TabLaunchType.FROM_RESTORE),
                        isNull(),
                        eq(0));

        TabRestoreDetails emptyIncognitoNtpDetails =
                new TabRestoreDetails(1, 0, TriState.TRUE, getOriginalNativeNtpUrl(), true);
        mPersistentStore.restoreTab(emptyIncognitoNtpDetails, null, false);
        verify(mIncognitoTabCreator)
                .createNewTab(
                        argThat(new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl())),
                        eq(TabLaunchType.FROM_RESTORE),
                        isNull(),
                        eq(0));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testNtpWithStateNotIgnoredDuringRestore() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        TabRestoreDetails ntpDetails =
                new TabRestoreDetails(1, 0, TriState.FALSE, getOriginalNativeNtpUrl(), false);
        TabState ntpState = new TabState();
        mPersistentStore.restoreTab(ntpDetails, ntpState, false);

        verify(mNormalTabCreator)
                .createFrozenTab(eq(ntpState), eq(1), anyInt(), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testActiveEmptyIncognitoNtpNotIgnoredDuringRestore() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(true);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mIncognitoTabModel);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        LoadUrlParamsUrlMatcher paramsMatcher =
                new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl());
        Tab emptyNtp = mock(Tab.class);
        when(mIncognitoTabCreator.createNewTab(
                        argThat(paramsMatcher), eq(TabLaunchType.FROM_RESTORE), isNull()))
                .thenReturn(emptyNtp);

        TabRestoreDetails emptyNtpDetails =
                new TabRestoreDetails(1, 0, TriState.TRUE, getOriginalNativeNtpUrl(), false);
        mPersistentStore.restoreTab(emptyNtpDetails, null, true);

        verify(mIncognitoTabCreator)
                .createNewTab(
                        argThat(new LoadUrlParamsUrlMatcher(getOriginalNativeNtpUrl())),
                        eq(TabLaunchType.FROM_RESTORE),
                        isNull(),
                        eq(0));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testReparentedTabNotIgnoredDuringRestore() {
        String url = "https://test.com";
        Tab tabToReparent = mock(Tab.class);
        when(tabToReparent.getId()).thenReturn(1);
        when(tabToReparent.getUrl()).thenReturn(new GURL(url));
        TabState expectedTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(1, expectedTabState);
        AsyncTabParamsManagerSingleton.getInstance()
                .add(
                        1,
                        new TabReparentingParams(
                                tabToReparent,
                                /* sourceSelector= */ null,
                                /* shouldReload= */ false,
                                /* finalizeCallback= */ null,
                                /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN));
        when(mNormalTabCreator.isReparenting(1)).thenReturn(true);
        when(mNormalTabCreator.createFrozenTab(
                        eq(expectedTabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tabToReparent);
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        TabRestoreDetails emptyNtpDetails = new TabRestoreDetails(1, 0, TriState.FALSE, url, false);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabRestoreMethod", TabRestoreMethod.REPARENTING);
        mPersistentStore.restoreTab(
                emptyNtpDetails, /* tabState= */ null, /* setAsActive= */ false);
        watcher.assertExpected();

        verify(mNormalTabCreator)
                .createFrozenTab(
                        eq(expectedTabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testReparentedTabWithTabStateDuringRestore() {
        String url = "https://test.com";
        AsyncTabParamsManagerSingleton.getInstance()
                .add(1, new AsyncTabCreationParams(new LoadUrlParams(url)));
        when(mNormalTabCreator.isReparenting(1)).thenReturn(true);
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        TabState tabState = new TabState();
        WebContentsState contentsState = mock(WebContentsState.class);
        tabState.contentsState = contentsState;
        File legacyFile = new File("legacy_file");
        tabState.legacyFileToDelete = legacyFile;
        tabState.shouldMigrate = true;

        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(1);
        when(tab.getUrl()).thenReturn(new GURL(url));
        when(mNormalTabCreator.createFrozenTab(
                        eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);

        TabRestoreDetails details =
                new TabRestoreDetails(1, 0, TriState.FALSE, url, /* fromMerge= */ false);
        var watcher2 =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.TabRestoreMethod", TabRestoreMethod.REPARENTING);
        mPersistentStore.restoreTab(details, tabState, /* setAsActive= */ false);
        watcher2.assertExpected();

        assertEquals(contentsState, tabState.contentsState);
        assertNull(tabState.legacyFileToDelete);
        assertTrue(
                mPersistentStore.getLegacyTabStateFilesToDeleteForTesting().contains(legacyFile));
        verify(mNormalTabCreator)
                .createFrozenTab(eq(tabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
        assertTrue(mPersistentStore.getTabsToMigrateForTesting().contains(tab));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testReparentedIncognitoTabNotIgnoredDuringRestore() {
        String url = "https://test.com";
        Tab tabToReparent = mock(Tab.class);
        when(tabToReparent.getId()).thenReturn(1);
        TabState expectedTabState = new TabState();
        TabStateExtractor.setTabStateForTesting(1, expectedTabState);
        AsyncTabParamsManagerSingleton.getInstance()
                .add(
                        1,
                        new TabReparentingParams(
                                tabToReparent,
                                /* sourceSelector= */ null,
                                /* shouldReload= */ false,
                                /* finalizeCallback= */ null,
                                /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN));
        when(mIncognitoTabCreator.isReparenting(1)).thenReturn(true);
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        TabRestoreDetails details =
                new TabRestoreDetails(1, 0, TriState.TRUE, url, /* fromMerge= */ false);
        mPersistentStore.restoreTab(details, /* tabState= */ null, /* setAsActive= */ false);

        verify(mIncognitoTabCreator)
                .createFrozenTab(
                        eq(expectedTabState), eq(1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testNotActiveIncognitoNtpIgnoredDuringRestore() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        TabRestoreDetails emptyNtpDetails =
                new TabRestoreDetails(1, 0, TriState.TRUE, getOriginalNativeNtpUrl(), false);
        mPersistentStore.restoreTab(emptyNtpDetails, null, false);

        verifyNoMoreInteractions(mIncognitoTabCreator);
    }

    @Test
    @Feature("TabPersistentStore")
    public void testActiveEmptyIncognitoNtpIgnoredDuringRestoreIfIncognitoLoadingIsDisabled() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(true, false);

        TabRestoreDetails emptyNtpDetails =
                new TabRestoreDetails(1, 0, TriState.TRUE, getOriginalNativeNtpUrl(), false);
        mPersistentStore.restoreTab(emptyNtpDetails, null, true);

        verifyNoMoreInteractions(mIncognitoTabCreator);
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_DECLUTTER_DEDUPE_TAB_IDS_KILL_SWITCH)
    public void testDuplicateTabIds() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        when(mNormalTabCreator.createFrozenTab(
                        any(), anyInt(), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(new GURL(RESTORE_TAB_STRING_1));

        TabRestoreDetails regularTabRestoreDetails =
                new TabRestoreDetails(
                        RESTORE_TAB_ID_1, 2, TriState.FALSE, RESTORE_TAB_STRING_1, false);
        TabRestoreDetails regularTabRestoreDetailsDupe =
                new TabRestoreDetails(
                        RESTORE_TAB_ID_1, 2, TriState.FALSE, RESTORE_TAB_STRING_1, false);
        TabState state = new TabState();
        mPersistentStore.restoreTab(regularTabRestoreDetails, state, false);
        mPersistentStore.restoreTab(regularTabRestoreDetailsDupe, state, false);

        // Restoring a dupe should only create a single tab, and skip the second.
        verify(mNormalTabCreator, times(1))
                .createFrozenTab(
                        eq(state), eq(RESTORE_TAB_ID_1), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSerializeTabModelSelector() {
        setupSerializationTestMocks();
        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        /* tabsBeingRestored= */ null,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals("Incorrect index for regular", 0, metadata.normalModelMetadata.index);
        // Verifies that the non-active NTP isn't saved.
        assertEquals(
                "Incorrect number of tabs in regular", 1, metadata.normalModelMetadata.ids.size());
        assertEquals(
                "Incorrect URL for regular tab.",
                REGULAR_TAB_STRING_1,
                metadata.normalModelMetadata.urls.get(0));

        assertEquals("Incorrect index for incognito", 1, metadata.incognitoModelMetadata.index);
        assertEquals(
                "Incorrect number of tabs in incognito",
                2,
                metadata.incognitoModelMetadata.ids.size());
        assertEquals(
                "Incorrect URL for first incognito tab.",
                INCOGNITO_TAB_STRING_1,
                metadata.incognitoModelMetadata.urls.get(0));
        assertEquals(
                "Incorrect URL for second incognito tab.",
                INCOGNITO_TAB_STRING_2,
                metadata.incognitoModelMetadata.urls.get(1));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSkipNonActiveNtpsWithSkippedNtpComeBeforeActiveTab() {
        setupSerializationTestMocksWithSkippedNtpComeBeforeActiveTab();
        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        /* tabsBeingRestored= */ null,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals("Incorrect index for regular", 0, metadata.normalModelMetadata.index);
        assertEquals(
                "Incorrect number of tabs in regular", 1, metadata.normalModelMetadata.ids.size());
        assertEquals(
                "Incorrect URL for regular tab.",
                REGULAR_TAB_STRING_1,
                metadata.normalModelMetadata.urls.get(0));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSkipNonActiveNtpsWithSkippedNtpComeAfterActiveTab() {
        setupSerializationTestMocks();
        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        /* tabsBeingRestored= */ null,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals("Incorrect index for regular", 0, metadata.normalModelMetadata.index);
        assertEquals(
                "Incorrect number of tabs in regular", 1, metadata.normalModelMetadata.ids.size());
        assertEquals(
                "Incorrect URL for regular tab.",
                REGULAR_TAB_STRING_1,
                metadata.normalModelMetadata.urls.get(0));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSkipNonActiveNtpsWithGroupedAndNavigableNtps_TabGroupStableIdsEnabled() {
        setupSerializationTestMocksWithGroupedAndNavigableNtps();
        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        /* tabsBeingRestored= */ null,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals("Incorrect index for regular", 1, metadata.normalModelMetadata.index);
        assertEquals(
                "Incorrect number of tabs in regular", 2, metadata.normalModelMetadata.ids.size());
        assertEquals(
                "Incorrect URL for first NTP.",
                getOriginalNativeNtpUrl(),
                metadata.normalModelMetadata.urls.get(0));
        assertEquals(
                "Incorrect id for first NTP.",
                1,
                metadata.normalModelMetadata.ids.get(0).intValue());
        assertEquals(
                "Incorrect URL for regular tab.",
                REGULAR_TAB_STRING_1,
                metadata.normalModelMetadata.urls.get(1));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testDoNotSkipNonActiveNtps_Recreation() {
        setupSerializationTestMocksWithSkippedNtpComeBeforeActiveTab();
        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        /* tabsBeingRestored= */ null,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ true);

        assertEquals("Incorrect index for regular", 1, metadata.normalModelMetadata.index);
        assertEquals(
                "Incorrect number of tabs in regular", 2, metadata.normalModelMetadata.ids.size());
        assertEquals(
                "Incorrect URL for regular tab.",
                getOriginalNativeNtpUrl(),
                metadata.normalModelMetadata.urls.get(0));
        assertEquals(
                "Incorrect URL for regular tab.",
                REGULAR_TAB_STRING_1,
                metadata.normalModelMetadata.urls.get(1));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSerializeTabModelSelector_tabsBeingRestored() {
        setupSerializationTestMocks();
        TabRestoreDetails regularTabRestoreDetails =
                new TabRestoreDetails(
                        RESTORE_TAB_ID_1, 2, TriState.FALSE, RESTORE_TAB_STRING_1, false);
        TabRestoreDetails incognitoTabRestoreDetails =
                new TabRestoreDetails(
                        RESTORE_TAB_ID_2, 3, TriState.TRUE, RESTORE_TAB_STRING_2, false);
        TabRestoreDetails unknownTabRestoreDetails =
                new TabRestoreDetails(
                        RESTORE_TAB_ID_3, 4, TriState.NOT_SET, RESTORE_TAB_STRING_3, false);
        List<TabRestoreDetails> tabRestoreDetails = new ArrayList<>();
        tabRestoreDetails.add(regularTabRestoreDetails);
        tabRestoreDetails.add(incognitoTabRestoreDetails);
        tabRestoreDetails.add(unknownTabRestoreDetails);

        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        tabRestoreDetails,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);
        assertEquals("Incorrect index for regular", 0, metadata.normalModelMetadata.index);
        assertEquals(
                "Incorrect number of tabs in regular", 2, metadata.normalModelMetadata.ids.size());
        assertEquals(
                "Incorrect URL for first regular tab.",
                REGULAR_TAB_STRING_1,
                metadata.normalModelMetadata.urls.get(0));
        assertEquals(
                "Incorrect URL for first second tab.",
                RESTORE_TAB_STRING_1,
                metadata.normalModelMetadata.urls.get(1));

        // TabRestoreDetails with unknown isIncognito should be appended to incognito list.
        assertEquals("Incorrect index for incognito", 1, metadata.incognitoModelMetadata.index);
        assertEquals(
                "Incorrect number of tabs in incognito",
                4,
                metadata.incognitoModelMetadata.ids.size());
        assertEquals(
                "Incorrect URL for first incognito tab.",
                INCOGNITO_TAB_STRING_1,
                metadata.incognitoModelMetadata.urls.get(0));
        assertEquals(
                "Incorrect URL for second incognito tab.",
                INCOGNITO_TAB_STRING_2,
                metadata.incognitoModelMetadata.urls.get(1));
        assertEquals(
                "Incorrect URL for third incognito tab.",
                RESTORE_TAB_STRING_2,
                metadata.incognitoModelMetadata.urls.get(2));
        assertEquals(
                "Incorrect URL for fourth \"incognito\" tab.",
                RESTORE_TAB_STRING_3,
                metadata.incognitoModelMetadata.urls.get(3));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSerializeTabModelSelector_tabsBeingRestoredPreservesOrder() {
        // Simulates a mid-restore save: active tab C restored first and a new tab N was opened
        // mid-restore, while A, B, D, E (out of queue order) and a merged tab M are still pending.
        // Non-merged pending tabs keep their original positions relative to C before N, while M is
        // appended at the very end.
        when(mTab.getId()).thenReturn(30);
        when(mTab.getUrl()).thenReturn(new GURL(RESTORE_TAB_STRING_2));
        when(mTab2.getId()).thenReturn(99);
        when(mTab2.getUrl()).thenReturn(new GURL(INCOGNITO_TAB_STRING_1));

        when(mNormalTabModel.index()).thenReturn(0);
        when(mNormalTabModel.iterator()).thenAnswer(inv -> List.of(mTab, mTab2).iterator());
        when(mIncognitoTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);

        String mergedTabUrl = "https://merged.com/";
        List<TabRestoreDetails> pendingTabs =
                List.of(
                        new TabRestoreDetails(
                                /* id= */ 60,
                                /* originalIndex= */ 0,
                                TriState.FALSE,
                                mergedTabUrl,
                                /* fromMerge= */ true),
                        new TabRestoreDetails(
                                /* id= */ 50,
                                /* originalIndex= */ 4,
                                TriState.FALSE,
                                INCOGNITO_TAB_STRING_2,
                                /* fromMerge= */ false),
                        new TabRestoreDetails(
                                /* id= */ 40,
                                /* originalIndex= */ 3,
                                TriState.FALSE,
                                RESTORE_TAB_STRING_3,
                                /* fromMerge= */ false),
                        new TabRestoreDetails(
                                /* id= */ 10,
                                /* originalIndex= */ 0,
                                TriState.FALSE,
                                REGULAR_TAB_STRING_1,
                                /* fromMerge= */ false),
                        new TabRestoreDetails(
                                /* id= */ 20,
                                /* originalIndex= */ 1,
                                TriState.FALSE,
                                RESTORE_TAB_STRING_1,
                                /* fromMerge= */ false));

        SparseIntArray normalTabsRestored = new SparseIntArray();
        normalTabsRestored.put(2, 30);

        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        pendingTabs,
                        normalTabsRestored,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals(
                "Pending tabs should preserve their original positions relative to active tab C"
                        + " and before mid-restore tab N, with merged tab M appended at the end.",
                List.of(10, 20, 30, 40, 50, 99, 60),
                metadata.normalModelMetadata.ids);
        assertEquals(
                "Pending tabs should preserve their original URL order relative to active tab C"
                        + " and before mid-restore tab N, with merged tab M appended at the end.",
                List.of(
                        REGULAR_TAB_STRING_1,
                        RESTORE_TAB_STRING_1,
                        RESTORE_TAB_STRING_2,
                        RESTORE_TAB_STRING_3,
                        INCOGNITO_TAB_STRING_2,
                        INCOGNITO_TAB_STRING_1,
                        mergedTabUrl),
                metadata.normalModelMetadata.urls);
        assertEquals(
                "Active index should still point at tab C.", 2, metadata.normalModelMetadata.index);
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSerializeTabModelSelector_tabsBeingRestoredBeforeAnyRestored() {
        when(mTab.getId()).thenReturn(99);
        when(mTab.getUrl()).thenReturn(new GURL(INCOGNITO_TAB_STRING_1));

        when(mNormalTabModel.index()).thenReturn(0);
        when(mNormalTabModel.iterator()).thenAnswer(inv -> List.of(mTab).iterator());
        when(mIncognitoTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);

        List<TabRestoreDetails> pendingTabs =
                List.of(
                        new TabRestoreDetails(
                                /* id= */ 20,
                                /* originalIndex= */ 1,
                                TriState.FALSE,
                                RESTORE_TAB_STRING_1,
                                /* fromMerge= */ false),
                        new TabRestoreDetails(
                                /* id= */ 10,
                                /* originalIndex= */ 0,
                                TriState.FALSE,
                                REGULAR_TAB_STRING_1,
                                /* fromMerge= */ false));

        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        pendingTabs,
                        /* normalTabsRestored= */ new SparseIntArray(),
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals(List.of(10, 20, 99), metadata.normalModelMetadata.ids);
        assertEquals(
                List.of(REGULAR_TAB_STRING_1, RESTORE_TAB_STRING_1, INCOGNITO_TAB_STRING_1),
                metadata.normalModelMetadata.urls);
        assertEquals(2, metadata.normalModelMetadata.index);
    }

    @Test
    @Feature("TabPersistentStore")
    public void testRestoreTab_fromMergeNotRecordedInRestoredMap() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);

        TabState state = new TabState();
        state.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(100),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        when(mNormalTabCreator.createFrozenTab(
                        eq(state), anyInt(), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(mTab);

        // Restore primary tab C (originalIndex=2), then merged tab M (originalIndex=0), then
        // primary tab D (originalIndex=3). Because M is not recorded in mNormalTabsRestored, D
        // should be placed at index 1 (after C, before M) rather than index 2.
        when(mNormalTabModel.getCount()).thenReturn(0);
        mPersistentStore.restoreTab(
                new TabRestoreDetails(
                        /* id= */ 30,
                        /* originalIndex= */ 2,
                        TriState.FALSE,
                        REGULAR_TAB_STRING_1,
                        /* fromMerge= */ false),
                state,
                /* setAsActive= */ false);
        when(mNormalTabModel.getCount()).thenReturn(1);
        mPersistentStore.restoreTab(
                new TabRestoreDetails(
                        /* id= */ 60,
                        /* originalIndex= */ 0,
                        TriState.FALSE,
                        RESTORE_TAB_STRING_1,
                        /* fromMerge= */ true),
                state,
                /* setAsActive= */ false);
        when(mNormalTabModel.getCount()).thenReturn(2);
        mPersistentStore.restoreTab(
                new TabRestoreDetails(
                        /* id= */ 40,
                        /* originalIndex= */ 3,
                        TriState.FALSE,
                        RESTORE_TAB_STRING_2,
                        /* fromMerge= */ false),
                state,
                /* setAsActive= */ false);

        verify(mNormalTabCreator)
                .createFrozenTab(eq(state), eq(40), eq(1), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testRestoreTabs_setActiveTabStopsAfterMergedTab() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);

        mPersistentStore.addTabToRestoreForTesting(
                new TabRestoreDetails(
                        /* id= */ 10,
                        /* originalIndex= */ 0,
                        TriState.FALSE,
                        REGULAR_TAB_STRING_1,
                        /* fromMerge= */ true));
        mPersistentStore.addTabToRestoreForTesting(
                new TabRestoreDetails(
                        /* id= */ 20,
                        /* originalIndex= */ 1,
                        TriState.FALSE,
                        RESTORE_TAB_STRING_1,
                        /* fromMerge= */ true));

        when(mTab.getId()).thenReturn(10);
        when(mNormalTabCreator.createNewTab(
                        any(), eq(TabLaunchType.FROM_RESTORE), isNull(), anyInt()))
                .thenReturn(mTab);
        when(mNormalTabModel.indexOf(mTab)).thenReturn(0);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(0, 1);

        mPersistentStore.restoreTabs(/* setActiveTab= */ true);

        verify(mNormalTabCreator, times(1))
                .createNewTab(any(), eq(TabLaunchType.FROM_RESTORE), isNull(), anyInt());
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSerializeTabModelSelector_closingTabsSkipped() {
        when(mNormalTabModel.getCount()).thenReturn(2);
        when(mNormalTabModel.index()).thenReturn(1);
        Tab regularTab1 = mock(Tab.class);
        when(regularTab1.getId()).thenReturn(11);
        when(regularTab1.getUrl()).thenReturn(new GURL(REGULAR_TAB_STRING_1));
        when(regularTab1.isClosing()).thenReturn(false);
        when(mNormalTabModel.getTabAtChecked(0)).thenReturn(regularTab1);
        Tab regularTab2 = mock(Tab.class);
        when(regularTab2.getId()).thenReturn(22);
        when(regularTab2.getUrl()).thenReturn(new GURL(RESTORE_TAB_STRING_2));
        when(regularTab2.isClosing()).thenReturn(true);
        when(mNormalTabModel.getTabAtChecked(1)).thenReturn(regularTab2);
        when(mTabModelSelector.getTotalTabCount()).thenReturn(2);
        when(mNormalTabModel.iterator())
                .thenAnswer(inv -> List.of(regularTab1, regularTab2).iterator());

        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        /* tabsBeingRestored= */ null,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals(1, metadata.normalModelMetadata.ids.size());
        assertEquals(1, metadata.normalModelMetadata.urls.size());
        assertEquals(0, metadata.normalModelMetadata.index);
        assertEquals(11, metadata.normalModelMetadata.ids.get(0).intValue());
        assertEquals(REGULAR_TAB_STRING_1, metadata.normalModelMetadata.urls.get(0));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testTabModelObserver_beforeAndAfterInit() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mNormalTabModel.getTabAtChecked(anyInt())).thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(GURL.emptyGURL());
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);
        mPersistentStore.onNativeLibraryReady();
        verify(mNormalTabModel).addObserver(mTabModelObserverCaptor.capture());

        // Before tab model restore, these signals should be ignored.
        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(mTab, TabSelectionType.FROM_USER, TabModel.INVALID_TAB_INDEX);
        verify(mSequencedTaskRunner, never()).execute(any(), any());

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        mTab,
                        TabLaunchType.FROM_RESTORE,
                        TabCreationState.FROZEN_ON_RESTORE,
                        /* markedForSelection= */ false);
        verify(mSequencedTaskRunner, never()).execute(any(), any());

        // Now they should all trigger saves.
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);

        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(mTab, TabSelectionType.FROM_USER, TabModel.INVALID_TAB_INDEX);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        mTab,
                        TabLaunchType.FROM_RESTORE,
                        TabCreationState.FROZEN_ON_RESTORE,
                        /* markedForSelection= */ false);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);
    }

    @Test
    @Feature("TabPersistentStore")
    public void testTabModelObserver_nonInitEvents() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mNormalTabModel.getTabAtChecked(anyInt())).thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(GURL.emptyGURL());
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);
        mPersistentStore.onNativeLibraryReady();
        verify(mNormalTabModel).addObserver(mTabModelObserverCaptor.capture());

        mTabModelObserverCaptor
                .getValue()
                .didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 0);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);

        mTabModelObserverCaptor
                .getValue()
                .didAddTab(
                        mTab,
                        TabLaunchType.FROM_LINK,
                        TabCreationState.FROZEN_ON_RESTORE,
                        /* markedForSelection= */ false);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSerializeTabModelSelector_skipsAppTabsPlaceholders() {
        Tab placeholderTab = mock(Tab.class);
        when(placeholderTab.getId()).thenReturn(10);
        when(placeholderTab.getUrl()).thenReturn(GURL.emptyGURL());
        when(placeholderTab.getUserDataHost()).thenReturn(new UserDataHost());
        AppTabsPlaceholder.mark(placeholderTab);

        Tab realTab = mock(Tab.class);
        when(realTab.getId()).thenReturn(20);
        when(realTab.getUrl()).thenReturn(new GURL(REGULAR_TAB_STRING_1));
        when(realTab.getUserDataHost()).thenReturn(new UserDataHost());

        when(mNormalTabModel.getCount()).thenReturn(2);
        when(mNormalTabModel.index()).thenReturn(1);
        when(mNormalTabModel.iterator())
                .thenAnswer(inv -> List.of(placeholderTab, realTab).iterator());
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mIncognitoTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);
        when(mIncognitoTabModel.iterator()).thenAnswer(inv -> Collections.emptyIterator());

        TabModelSelectorMetadata metadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        /* tabsBeingRestored= */ null,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals(0, metadata.normalModelMetadata.index);
        assertEquals(List.of(20), metadata.normalModelMetadata.ids);
        assertEquals(List.of(REGULAR_TAB_STRING_1), metadata.normalModelMetadata.urls);

        // Also skip when the active tab itself is the only placeholder tab.
        when(mNormalTabModel.getCount()).thenReturn(1);
        when(mNormalTabModel.index()).thenReturn(0);
        when(mNormalTabModel.iterator()).thenAnswer(inv -> List.of(placeholderTab).iterator());

        TabModelSelectorMetadata placeholderOnlyMetadata =
                TabPersistentStoreImpl.extractTabMetadataFromSelector(
                        mTabModelSelector,
                        /* tabsBeingRestored= */ null,
                        /* normalTabsRestored= */ null,
                        /* incognitoTabsRestored= */ null,
                        /* isRecreating= */ false);

        assertEquals(0, placeholderOnlyMetadata.normalModelMetadata.index);
        assertTrue(placeholderOnlyMetadata.normalModelMetadata.ids.isEmpty());
    }

    @Test
    @Feature("TabPersistentStore")
    public void testTabModelObserver_ignoresAppTabsPlaceholderEvents() {
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);

        Tab placeholderTab = mock(Tab.class);
        when(placeholderTab.getId()).thenReturn(10);
        when(placeholderTab.getUrl()).thenReturn(GURL.emptyGURL());
        when(placeholderTab.getUserDataHost()).thenReturn(new UserDataHost());
        AppTabsPlaceholder.mark(placeholderTab);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.CUSTOM,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ false);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);
        mPersistentStore.onNativeLibraryReady();
        verify(mNormalTabModel).addObserver(mTabModelObserverCaptor.capture());

        TabModelObserver observer = mTabModelObserverCaptor.getValue();
        observer.didAddTab(
                placeholderTab,
                TabLaunchType.FROM_EXTERNAL_APP,
                TabCreationState.LIVE_IN_FOREGROUND,
                /* markedForSelection= */ true);
        observer.didSelectTab(placeholderTab, TabSelectionType.FROM_NEW, /* lastId= */ 0);
        observer.onFinishingMultipleTabClosure(List.of(placeholderTab), /* canRestore= */ false);
        observer.tabRemoved(placeholderTab);
        mPersistentStore.addTabToSaveQueue(placeholderTab);

        verify(mSequencedTaskRunner, never()).execute(any(), any());
        assertFalse(mPersistentStore.isTabPendingSave(placeholderTab));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testWillCloseAllTabs_CancelsTabLoading() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);
        mPersistentStore.onNativeLibraryReady();
        verify(mNormalTabModel).addObserver(mTabModelObserverCaptor.capture());

        Tab tab = mock(Tab.class);
        when(tab.isIncognito()).thenReturn(true);
        mTabModelObserverCaptor
                .getValue()
                .willCloseTabs(List.of(tab), /* isAllTabs= */ true, /* allowUndo= */ false);

        TabRestoreDetails details =
                new TabRestoreDetails(1, 0, TriState.TRUE, getOriginalNativeNtpUrl(), false);
        mPersistentStore.restoreTab(details, null, true);

        verifyNoMoreInteractions(mIncognitoTabCreator);
    }

    @Test
    @Feature("TabPersistentStore")
    public void testPauseSaveTabList_OnlySavesWhenDirty() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mNormalTabModel.getTabAtChecked(anyInt())).thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(GURL.emptyGURL());
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);
        mPersistentStore.onNativeLibraryReady();
        verify(mNormalTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver observer = mTabModelObserverCaptor.getValue();

        observer.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 0);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);

        mPersistentStore.pauseSaveTabList();
        observer.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 0);
        verify(mSequencedTaskRunner, never()).execute(any(), any());

        mPersistentStore.resumeSaveTabList(() -> {});
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);

        observer.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 0);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);

        mPersistentStore.pauseSaveTabList();
        mPersistentStore.resumeSaveTabList(() -> {});
        verify(mSequencedTaskRunner, never()).execute(any(), any());

        observer.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 0);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSaveState_currentTabDirtyCleared() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mNormalTabModel.getTabAtChecked(anyInt())).thenReturn(mTab);
        when(mNormalTabModel.getTabAt(anyInt())).thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(GURL.emptyGURL());
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);

        UserDataHost userDataHost = new UserDataHost();
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        TabState tabState = new TabState();
        tabState.contentsState = new WebContentsState(ByteBuffer.allocateDirect(4), 1);
        TabStateExtractor.setTabStateForTesting(0, tabState);
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabPersistentStoreImpl.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributesRegistry.getAttributesFor(mTab, TabPersistentStoreImpl.class)
                .updateIsDirty(DirtinessState.UNTIDY);
        assertEquals(
                DirtinessState.UNTIDY,
                TabStateAttributesRegistry.getAttributesFor(mTab, TabPersistentStoreImpl.class)
                        .getDirtinessState());

        mPersistentStore.saveState();

        assertEquals(
                DirtinessState.CLEAN,
                TabStateAttributesRegistry.getAttributesFor(mTab, TabPersistentStoreImpl.class)
                        .getDirtinessState());
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSaveState_currentTabWithNullContentsState_remainsUntidy() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mNormalTabModel.getTabAtChecked(anyInt())).thenReturn(mTab);
        when(mNormalTabModel.getTabAt(anyInt())).thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(GURL.emptyGURL());
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);

        UserDataHost userDataHost = new UserDataHost();
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabPersistentStoreImpl.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributesRegistry.getAttributesFor(mTab, TabPersistentStoreImpl.class)
                .updateIsDirty(DirtinessState.DIRTY);

        mPersistentStore.saveState();

        assertEquals(
                DirtinessState.UNTIDY,
                TabStateAttributesRegistry.getAttributesFor(mTab, TabPersistentStoreImpl.class)
                        .getDirtinessState());
    }

    @Test
    @Feature({"TabPersistentStore"})
    public void testShouldSkipTab_PinnedNtpIsNotSkipped() {
        GURL ntpGurl = new GURL(getOriginalNativeNtpUrl());
        GURL regularGurl = new GURL(REGULAR_TAB_STRING_1);

        // Pinned NTPs should not be skipped.
        when(mTab.getUrl()).thenReturn(ntpGurl);
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getIsPinned()).thenReturn(true);
        assertFalse(
                "Pinned NTPs should not be skipped.",
                TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));

        // Pinned regular tabs should not be skipped.
        when(mTab.getUrl()).thenReturn(regularGurl);
        when(mTab.isNativePage()).thenReturn(false);
        when(mTab.getIsPinned()).thenReturn(true);
        assertFalse(
                "Pinned regular tabs should not be skipped.",
                TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));
    }

    @Test
    @Feature({"TabPersistentStore"})
    public void testShouldNotSkipNtpsOnRecreating() {
        GURL ntpGurl = new GURL(getOriginalNativeNtpUrl());

        // When the activity is recreating, non-pinned NTPs should not be skipped.
        when(mTab.getUrl()).thenReturn(ntpGurl);
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getIsPinned()).thenReturn(false);
        assertFalse(
                "Pinned NTPs should not be skipped.",
                TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ true));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testRegularTabsNotAddedToQueue() {
        TabModelSelectorMetadata metadata =
                new TabModelSelectorMetadata(
                        new TabMetadataFileManager.TabModelMetadata(0),
                        new TabMetadataFileManager.TabModelMetadata(0));
        metadata.normalModelMetadata.ids.add(1);
        metadata.normalModelMetadata.urls.add(REGULAR_TAB_STRING_1);
        metadata.incognitoModelMetadata.ids.add(2);
        metadata.incognitoModelMetadata.urls.add(INCOGNITO_TAB_STRING_1);

        File stateFile =
                new File(
                        mTemporaryFolder.getRoot(),
                        TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "state_files_yay");
        TabMetadataFileManager.saveListToFile(stateFile, metadata);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        // Ensure mPrefetchTabListTask completes.
        RobolectricUtil.runAllBackgroundAndUi();

        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ true);

        // Verify that only the incognito tab was restored.
        verify(mPersistencePolicy).notifyStateLoaded(eq(1));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testIncognitoTabsNotAddedToQueue() {
        TabModelSelectorMetadata metadata =
                new TabModelSelectorMetadata(
                        new TabMetadataFileManager.TabModelMetadata(0),
                        new TabMetadataFileManager.TabModelMetadata(0));
        metadata.normalModelMetadata.ids.add(1);
        metadata.normalModelMetadata.urls.add(REGULAR_TAB_STRING_1);
        metadata.incognitoModelMetadata.ids.add(2);
        metadata.incognitoModelMetadata.urls.add(INCOGNITO_TAB_STRING_1);

        File stateFile =
                new File(
                        mTemporaryFolder.getRoot(),
                        TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "state_files_yay");
        TabMetadataFileManager.saveListToFile(stateFile, metadata);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        // Ensure mPrefetchTabListTask completes.
        RobolectricUtil.runAllBackgroundAndUi();

        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ true, /* ignoreRegularFiles= */ false);

        // Verify that only the regular tab was restored.
        // The mock mPersistencePolicy.notifyStateLoaded is called with the count of restored tabs.
        verify(mPersistencePolicy).notifyStateLoaded(eq(1));
    }

    private void setupSerializationTestMocks() {
        when(mNormalTabModel.getCount()).thenReturn(2);
        when(mNormalTabModel.index()).thenReturn(0);
        Tab regularTab1 = mock(Tab.class);
        GURL gurl = new GURL(REGULAR_TAB_STRING_1);
        when(regularTab1.getUrl()).thenReturn(gurl);
        when(mNormalTabModel.getTabAtChecked(0)).thenReturn(regularTab1);

        Tab regularNtpTab1 = mock(Tab.class);
        GURL ntpGurl = new GURL(getOriginalNativeNtpUrl());
        when(regularNtpTab1.getUrl()).thenReturn(ntpGurl);
        when(regularNtpTab1.isNativePage()).thenReturn(true);
        when(mNormalTabModel.getTabAtChecked(1)).thenReturn(regularNtpTab1);
        when(mNormalTabModel.iterator())
                .thenAnswer(inv -> List.of(regularTab1, regularNtpTab1).iterator());

        when(mIncognitoTabModel.getCount()).thenReturn(2);
        when(mIncognitoTabModel.index()).thenReturn(1);
        Tab incognitoTab1 = mock(Tab.class);
        gurl = new GURL(INCOGNITO_TAB_STRING_1);
        when(incognitoTab1.getUrl()).thenReturn(gurl);
        when(incognitoTab1.isIncognito()).thenReturn(true);
        when(mIncognitoTabModel.getTabAtChecked(0)).thenReturn(incognitoTab1);

        Tab incognitoTab2 = mock(Tab.class);
        gurl = new GURL(INCOGNITO_TAB_STRING_2);
        when(incognitoTab2.getUrl()).thenReturn(gurl);
        when(incognitoTab2.isIncognito()).thenReturn(true);
        when(mIncognitoTabModel.getTabAtChecked(1)).thenReturn(incognitoTab2);
        when(mIncognitoTabModel.iterator())
                .thenAnswer(inv -> List.of(incognitoTab1, incognitoTab2).iterator());

        when(mTabModelSelector.getTotalTabCount()).thenReturn(4);
    }

    private void setupSerializationTestMocksWithSkippedNtpComeBeforeActiveTab() {
        when(mNormalTabModel.getCount()).thenReturn(2);
        // Sets a non active Ntp is the first Tab, and a regular Tab is the second one and the
        // current active Tab.
        when(mNormalTabModel.index()).thenReturn(1);
        Tab regularNtpTab1 = mock(Tab.class);
        GURL ntpGurl = new GURL(getOriginalNativeNtpUrl());
        when(regularNtpTab1.getUrl()).thenReturn(ntpGurl);
        when(regularNtpTab1.isNativePage()).thenReturn(true);
        when(mNormalTabModel.getTabAtChecked(0)).thenReturn(regularNtpTab1);

        Tab regularTab1 = mock(Tab.class);
        GURL gurl = new GURL(REGULAR_TAB_STRING_1);
        when(regularTab1.getUrl()).thenReturn(gurl);
        when(mNormalTabModel.getTabAtChecked(1)).thenReturn(regularTab1);
        when(mNormalTabModel.iterator())
                .thenAnswer(inv -> List.of(regularNtpTab1, regularTab1).iterator());

        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mIncognitoTabModel.iterator()).thenAnswer(inv -> Collections.emptyList().iterator());
    }

    private void setupSerializationTestMocksWithGroupedAndNavigableNtps() {
        when(mNormalTabModel.getCount()).thenReturn(3);
        when(mNormalTabModel.index()).thenReturn(2);

        GURL ntpGurl = new GURL(getOriginalNativeNtpUrl());

        // Non-active NTP with no state.
        Tab regularNtpTab1 = mock(Tab.class);
        when(regularNtpTab1.getId()).thenReturn(0);
        when(regularNtpTab1.getUrl()).thenReturn(ntpGurl);
        when(regularNtpTab1.isNativePage()).thenReturn(true);
        when(mNormalTabModel.getTabAtChecked(0)).thenReturn(regularNtpTab1);

        // Non-active NTP with tab group.
        Tab regularNtpTab2 = mock(Tab.class);
        when(regularNtpTab2.getId()).thenReturn(1);
        when(regularNtpTab2.getUrl()).thenReturn(ntpGurl);
        when(regularNtpTab2.isNativePage()).thenReturn(true);
        when(regularNtpTab2.getTabGroupId()).thenReturn(TabGroupId.generateNew());
        when(mNormalTabModel.getTabAtChecked(1)).thenReturn(regularNtpTab2);

        // Regular selected tab.
        Tab regularTab1 = mock(Tab.class);
        GURL gurl = new GURL(REGULAR_TAB_STRING_1);
        when(regularTab1.getUrl()).thenReturn(gurl);
        when(mNormalTabModel.getTabAtChecked(2)).thenReturn(regularTab1);
        when(mNormalTabModel.iterator())
                .thenAnswer(inv -> List.of(regularNtpTab1, regularNtpTab2, regularTab1).iterator());

        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mIncognitoTabModel.iterator()).thenAnswer(inv -> Collections.emptyList().iterator());
    }

    private static class LoadUrlParamsUrlMatcher implements ArgumentMatcher<LoadUrlParams> {
        private final String mUrl;

        LoadUrlParamsUrlMatcher(String url) {
            mUrl = url;
        }

        @Override
        public boolean matches(LoadUrlParams argument) {
            return TextUtils.equals(mUrl, argument.getUrl());
        }
    }

    @Test
    @Feature("TabPersistentStore")
    public void testGetTabListForClosedWindow() throws Exception {
        // Set base directory for tests.
        TabStateDirectory.setBaseStateDirectoryForTests(mTemporaryFolder.getRoot());
        TabStateDirectory.resetTabbedModeStateDirectoryForTesting();

        int instanceId = 42;
        TabModelSelectorMetadata metadata =
                new TabModelSelectorMetadata(
                        new TabMetadataFileManager.TabModelMetadata(/* selectedIndex= */ 1),
                        new TabMetadataFileManager.TabModelMetadata(
                                /* selectedIndex= */ TabList.INVALID_TAB_INDEX));

        // Normal tabs:
        metadata.normalModelMetadata.ids.add(10);
        metadata.normalModelMetadata.urls.add("https://normal1.com");
        metadata.normalModelMetadata.ids.add(20);
        metadata.normalModelMetadata.urls.add("https://normal2.com");

        // Incognito tabs:
        metadata.incognitoModelMetadata.ids.add(30);
        metadata.incognitoModelMetadata.urls.add("https://incognito1.com");

        // Write file to the tabbed mode directory.
        File dir = TabStateDirectory.getOrCreateTabbedModeStateDirectory();
        File file =
                new File(
                        dir,
                        TabMetadataFileManager.getMetadataFileName(Integer.toString(instanceId)));
        TabMetadataFileManager.saveListToFile(file, metadata);

        // Query tab list.
        List<TabPersistentStoreImpl.ClosedWindowTabInfo> tabs =
                TabPersistentStoreImpl.getTabListForClosedWindow(instanceId);

        // Verify results. Incognito should be ignored.
        assertThat(tabs).hasSize(2);

        // First tab:
        assertThat(tabs.get(0).id).isEqualTo(10);
        assertThat(tabs.get(0).url.getSpec()).isEqualTo("https://normal1.com/");
        assertThat(tabs.get(0).isActive).isFalse();

        // Second tab (active):
        assertThat(tabs.get(1).id).isEqualTo(20);
        assertThat(tabs.get(1).url.getSpec()).isEqualTo("https://normal2.com/");
        assertThat(tabs.get(1).isActive).isTrue();
    }

    @Test
    @Feature({"TabPersistentStore"})
    public void testOrchestratorTypeInstantiation() {
        for (@TabOrchestratorType
        int type :
                new int[] {
                    TabOrchestratorType.TABBED,
                    TabOrchestratorType.CUSTOM,
                    TabOrchestratorType.ARCHIVED,
                    TabOrchestratorType.HEADLESS
                }) {
            TabPersistentStoreImpl store =
                    new TabPersistentStoreImpl(
                            type,
                            mPersistencePolicy,
                            ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                            mTabModelSelector,
                            mTabCreatorManager,
                            mTabWindowManager,
                            mSessionStateCryptor,
                            /* isAuthoritative= */ false,
                            /* recordLegacyTabCountMetrics= */ false);
            assertThat(store).isNotNull();
        }
    }

    @Test
    @Feature({"TabPersistentStore"})
    public void testHeadlessSaveSkippingSemantics() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mNormalTabModel.getTabAtChecked(anyInt())).thenReturn(mTab);
        when(mTab.getUrl()).thenReturn(GURL.emptyGURL());

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);
        TabPersistentStoreImpl headlessStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.HEADLESS,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ false);
        headlessStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);
        headlessStore.onNativeLibraryReady();
        verify(mNormalTabModel).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver headlessObserver = mTabModelObserverCaptor.getValue();

        headlessObserver.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 0);
        verify(mSequencedTaskRunner, never()).execute(any(), any());

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        headlessObserver.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 0);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);
        TabPersistentStoreImpl tabbedStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ false);
        tabbedStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);
        tabbedStore.onNativeLibraryReady();
        verify(mNormalTabModel, times(2)).addObserver(mTabModelObserverCaptor.capture());
        TabModelObserver tabbedObserver = mTabModelObserverCaptor.getValue();

        tabbedObserver.didSelectTab(mTab, TabSelectionType.FROM_USER, /* lastId= */ 0);
        verify(mSequencedTaskRunner).execute(any(), any());
    }

    @Test(expected = IllegalStateException.class)
    @Feature({"TabPersistentStore"})
    public void testOrchestratorTypeInstantiation_InvalidType() {
        TabPersistentStoreImpl store =
                new TabPersistentStoreImpl(
                        -1,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ false,
                        /* recordLegacyTabCountMetrics= */ false);
        store.saveState();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_interceptedByBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestoreDetails details =
                new TabRestoreDetails(
                        101, 0, TriState.FALSE, "https://google.com/", /* fromMerge= */ false);
        Tab realizedTab = mock(Tab.class);
        when(realizedTab.getId()).thenReturn(101);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));
        BackgroundPoolTab backgroundPoolTab = mock(BackgroundPoolTab.class);
        when(mBackgroundTabPool.loadTabByPlaceholderId(101)).thenReturn(backgroundPoolTab);
        when(backgroundPoolTab.attachTab(eq(mNormalTabModel), eq(0))).thenReturn(realizedTab);
        when(mNormalTabModel.indexOf(realizedTab)).thenReturn(0);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(/* setActiveTab= */ true);
        mPersistentStore.restoreTab(details, /* tabState= */ null, /* setAsActive= */ false);

        verify(mBackgroundTabPool).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool).loadTabByPlaceholderId(101);
        verify(backgroundPoolTab).attachTab(eq(mNormalTabModel), eq(0));
        verify(mNormalTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_nonAuthoritativeStore_skipsBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestoreDetails details =
                new TabRestoreDetails(101, 0, TriState.FALSE, "https://google.com/", false);
        Tab newTab = mock(Tab.class);
        when(newTab.getId()).thenReturn(101);
        when(mNormalTabCreator.createNewTab(any(), anyInt(), any(), anyInt())).thenReturn(newTab);
        when(mNormalTabModel.indexOf(newTab)).thenReturn(0);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ false,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(true);
        mPersistentStore.restoreTab(details, null, /* setAsActive= */ false);

        verify(mBackgroundTabPool, never()).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool, never()).loadTabByPlaceholderId(anyInt());
        verify(mNormalTabCreator).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_backgroundTabDeduplicationViaSeenTabIds() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestoreDetails details =
                new TabRestoreDetails(101, 0, TriState.FALSE, "https://google.com/", false);
        BackgroundPoolTab backgroundPoolTab = mock(BackgroundPoolTab.class);
        Tab restoredTab = mock(Tab.class);
        when(restoredTab.getId()).thenReturn(101);
        when(backgroundPoolTab.attachTab(eq(mNormalTabModel), eq(0))).thenReturn(restoredTab);
        when(mBackgroundTabPool.loadTabByPlaceholderId(101)).thenReturn(backgroundPoolTab);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(true);
        mPersistentStore.restoreTab(details, null, /* setAsActive= */ false);

        // First call restores via pool.
        verify(mBackgroundTabPool, times(1)).loadTabByPlaceholderId(101);

        // Second call with same tab ID should be ignored because of mSeenTabIds.
        mPersistentStore.restoreTab(details, null, /* setAsActive= */ false);
        verify(mBackgroundTabPool, times(1)).loadTabByPlaceholderId(101);
        verify(mNormalTabCreator, never()).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_nonTabbed_skipsBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestoreDetails details =
                new TabRestoreDetails(
                        101, 0, TriState.FALSE, "https://google.com/", /* fromMerge= */ false);
        Tab newTab = mock(Tab.class);
        when(newTab.getId()).thenReturn(101);
        when(mNormalTabCreator.createNewTab(any(), anyInt(), any(), anyInt())).thenReturn(newTab);
        when(mNormalTabModel.indexOf(newTab)).thenReturn(0);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.CUSTOM,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(/* setActiveTab= */ true);
        mPersistentStore.restoreTab(details, /* tabState= */ null, /* setAsActive= */ false);

        verify(mBackgroundTabPool, never()).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool, never()).loadTabByPlaceholderId(anyInt());
        verify(mNormalTabCreator).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_backgroundTabPoolFeatureDisabled() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestoreDetails details =
                new TabRestoreDetails(
                        101, 0, TriState.FALSE, "https://google.com/", /* fromMerge= */ false);
        Tab newTab = mock(Tab.class);
        when(newTab.getId()).thenReturn(101);
        when(mNormalTabCreator.createNewTab(any(), anyInt(), any(), anyInt())).thenReturn(newTab);
        when(mNormalTabModel.indexOf(newTab)).thenReturn(0);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(/* setActiveTab= */ true);
        mPersistentStore.restoreTab(details, /* tabState= */ null, /* setAsActive= */ false);

        verify(mBackgroundTabPool, never()).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool, never()).loadTabByPlaceholderId(anyInt());
        verify(mNormalTabCreator).createNewTab(any(), anyInt(), any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_incognito_skipsBackgroundTabPool() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        TabRestoreDetails details =
                new TabRestoreDetails(
                        101, 0, TriState.TRUE, "https://google.com/", /* fromMerge= */ false);
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(101);
        TabState tabState = new TabState();
        tabState.isIncognito = true;
        when(mIncognitoTabCreator.createFrozenTab(
                        eq(tabState), eq(101), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab);
        when(mIncognitoTabModel.indexOf(tab)).thenReturn(0);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(/* setActiveTab= */ true);
        mPersistentStore.restoreTab(details, tabState, /* setAsActive= */ false);

        verify(mBackgroundTabPool, never()).loadTabByPlaceholderId(anyInt());
        verify(mIncognitoTabCreator)
                .createFrozenTab(eq(tabState), eq(101), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTab_poolLoadFailure_fallsBackToTabCreator() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));
        when(mBackgroundTabPool.loadTabByPlaceholderId(101)).thenReturn(null);

        TabRestoreDetails details =
                new TabRestoreDetails(
                        101, 0, TriState.FALSE, "https://google.com/", /* fromMerge= */ false);
        TabState tabState = new TabState();
        Tab fallbackTab = mock(Tab.class);
        when(fallbackTab.getId()).thenReturn(101);
        when(fallbackTab.getUrl()).thenReturn(new GURL("https://google.com/"));
        when(mNormalTabCreator.createFrozenTab(
                        eq(tabState), eq(101), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(fallbackTab);
        when(mNormalTabModel.indexOf(fallbackTab)).thenReturn(0);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(/* setActiveTab= */ true);
        mPersistentStore.restoreTab(details, tabState, /* setAsActive= */ false);

        verify(mBackgroundTabPool).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool).loadTabByPlaceholderId(101);
        verify(mNormalTabCreator)
                .createFrozenTab(eq(tabState), eq(101), eq(0), eq(TabLaunchType.FROM_RESTORE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testSeenTabUrlMap_lifecycleAndMetrics() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        assertNull(mPersistentStore.getSeenTabUrlMapForTesting());

        TabRestoreDetails details1 =
                new TabRestoreDetails(
                        /* id= */ 1,
                        /* originalIndex= */ 0,
                        /* isIncognito= */ TriState.FALSE,
                        REGULAR_TAB_STRING_1,
                        /* fromMerge= */ false);
        TabRestoreDetails details2 =
                new TabRestoreDetails(
                        /* id= */ 2,
                        /* originalIndex= */ 1,
                        /* isIncognito= */ TriState.FALSE,
                        REGULAR_TAB_STRING_1,
                        /* fromMerge= */ false);
        mPersistentStore.addTabToRestoreForTesting(details1);
        mPersistentStore.addTabToRestoreForTesting(details2);

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(1);
        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        when(mNormalTabCreator.createNewTab(
                        any(), eq(TabLaunchType.FROM_RESTORE), isNull(), anyInt()))
                .thenReturn(tab1, tab2);
        when(mNormalTabModel.indexOf(any())).thenReturn(0);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Tabs.Startup.UniqueUrlCount.Regular", /* value= */ 2);

        mPersistentStore.restoreTabs(/* setActiveTab= */ true);

        // Map is populated during restore.
        Map<String, Integer> seenMap = mPersistentStore.getSeenTabUrlMapForTesting();
        assertThat(seenMap).containsExactly(REGULAR_TAB_STRING_1, 1);

        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(mPersistentStore.getSeenTabUrlMapForTesting());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreTab_usesFastPathWithKnownIsIncognito_syncAndBatch() {
        TabState regularState = new TabState();
        regularState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        regularState.url = new GURL(REGULAR_TAB_STRING_1);
        TabStateFileManager.saveStateInternal(
                TabStateFileManager.getTabStateFile(
                        mTemporaryFolder.getRoot(),
                        /* tabId= */ 1,
                        /* encrypted= */ false,
                        /* isFlatbuffer= */ true),
                regularState,
                /* encrypted= */ false,
                mSessionStateCryptor);

        TabState incognitoState = new TabState();
        incognitoState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        incognitoState.isIncognito = true;
        incognitoState.url = new GURL(INCOGNITO_TAB_STRING_1);
        TabStateFileManager.saveStateInternal(
                TabStateFileManager.getTabStateFile(
                        mTemporaryFolder.getRoot(),
                        /* tabId= */ 2,
                        /* encrypted= */ true,
                        /* isFlatbuffer= */ true),
                incognitoState,
                /* encrypted= */ true,
                mSessionStateCryptor);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        Tab tab1 = mock(Tab.class);
        when(tab1.getId()).thenReturn(1);
        when(tab1.getUrl()).thenReturn(new GURL(REGULAR_TAB_STRING_1));
        Tab tab2 = mock(Tab.class);
        when(tab2.getId()).thenReturn(2);
        when(tab2.getUrl()).thenReturn(new GURL(INCOGNITO_TAB_STRING_1));
        when(mNormalTabCreator.createFrozenTab(
                        any(TabState.class), eq(1), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab1);
        when(mIncognitoTabCreator.createFrozenTab(
                        any(TabState.class), eq(2), anyInt(), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(tab2);

        TabRestoreDetails details1 =
                new TabRestoreDetails(
                        /* id= */ 1,
                        /* originalIndex= */ 0,
                        /* isIncognito= */ TriState.FALSE,
                        REGULAR_TAB_STRING_1,
                        /* fromMerge= */ false);
        TabRestoreDetails details2 =
                new TabRestoreDetails(
                        /* id= */ 2,
                        /* originalIndex= */ 0,
                        /* isIncognito= */ TriState.TRUE,
                        INCOGNITO_TAB_STRING_1,
                        /* fromMerge= */ false);
        mPersistentStore.addTabToRestoreForTesting(details1);
        mPersistentStore.addTabToRestoreForTesting(details2);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Tabs.TabState.RestoreMethod",
                                TabStateRestoreMethod.FLATBUFFER,
                                TabStateRestoreMethod.FLATBUFFER)
                        .expectNoRecords("Tabs.TabState.MigrationStatus")
                        .build();

        // Synchronous UI-thread path via maybeRestoreTabState.
        mPersistentStore.restoreTabStateForId(1);
        verify(mNormalTabCreator)
                .createFrozenTab(
                        any(TabState.class), eq(1), anyInt(), eq(TabLaunchType.FROM_RESTORE));

        // Asynchronous batch path via LoadTabsTask.restoreTabState.
        mPersistentStore.restoreTabs(/* setActiveTab= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mIncognitoTabCreator)
                .createFrozenTab(
                        any(TabState.class), eq(2), anyInt(), eq(TabLaunchType.FROM_RESTORE));

        watcher.assertExpected();
    }

    @Test
    public void testRestoreTab_nullSeenTabUrlMap_noCrash() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        assertNull(mPersistentStore.getSeenTabUrlMapForTesting());

        TabRestoreDetails details =
                new TabRestoreDetails(
                        /* id= */ 1,
                        /* originalIndex= */ 0,
                        /* isIncognito= */ TriState.FALSE,
                        REGULAR_TAB_STRING_1,
                        /* fromMerge= */ false);

        // Calling restoreTab directly while mSeenTabUrlMap is null should not throw NPE.
        mPersistentStore.restoreTab(details, /* tabState= */ null, /* setAsActive= */ false);
        assertNull(mPersistentStore.getSeenTabUrlMapForTesting());

        // Calling restoreTab after clearState() where mSeenTabUrlMap is nulled should also be safe.
        mPersistentStore.clearState();
        assertNull(mPersistentStore.getSeenTabUrlMapForTesting());
        mPersistentStore.restoreTab(details, /* tabState= */ null, /* setAsActive= */ false);

        // Calling restoreTab after destroy() where mSeenTabUrlMap is nulled should also be safe.
        mPersistentStore.destroy();
        assertNull(mPersistentStore.getSeenTabUrlMapForTesting());
        mPersistentStore.restoreTab(details, /* tabState= */ null, /* setAsActive= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTabs_restoresRemainingBackgroundTabsAtEnd() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders()).thenReturn(Set.of(201));
        when(mBackgroundTabPool.getLiveTab(201)).thenReturn(null);
        BackgroundPoolTab remainingTab = mock(BackgroundPoolTab.class);
        Tab restoredTab = mock(Tab.class);
        when(restoredTab.getId()).thenReturn(201);
        when(mBackgroundTabPool.loadTabByOriginalId(201)).thenReturn(remainingTab);
        when(mNormalTabModel.getCount()).thenReturn(2);
        when(remainingTab.attachTab(eq(mNormalTabModel), eq(2))).thenReturn(restoredTab);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(/* setActiveTab= */ false);

        verify(mBackgroundTabPool).claimTabIdsWithoutPlaceholders();
        verify(mBackgroundTabPool).loadTabByOriginalId(201);
        verify(remainingTab).attachTab(eq(mNormalTabModel), eq(2));
        verify(mBackgroundTabPool).cleanupPostRestore();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTabs_claimsRemainingBackgroundTabsAndRestoresAtEnd() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders()).thenReturn(Set.of(201));
        when(mBackgroundTabPool.getLiveTab(201)).thenReturn(null);

        // Placeholder tab for 101
        BackgroundPoolTab placeholderTab101 = mock(BackgroundPoolTab.class);
        Tab restoredTab101 = mock(Tab.class);
        when(restoredTab101.getId()).thenReturn(101);
        when(mBackgroundTabPool.loadTabByPlaceholderId(101)).thenReturn(placeholderTab101);
        when(placeholderTab101.attachTab(eq(mNormalTabModel), eq(0))).thenReturn(restoredTab101);

        // Remaining tab for 201
        BackgroundPoolTab remainingTab201 = mock(BackgroundPoolTab.class);
        Tab restoredTab201 = mock(Tab.class);
        when(restoredTab201.getId()).thenReturn(201);
        when(mBackgroundTabPool.loadTabByOriginalId(201)).thenReturn(remainingTab201);
        when(mNormalTabModel.getCount()).thenReturn(1).thenReturn(2);
        when(remainingTab201.attachTab(eq(mNormalTabModel), eq(1))).thenReturn(restoredTab201);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        // Metadata restoration restores placeholder 101
        TabRestoreDetails details101 =
                new TabRestoreDetails(101, 0, TriState.FALSE, "https://google.com/", false);
        mPersistentStore.restoreTabs(/* setActiveTab= */ false);
        mPersistentStore.restoreTab(details101, null, /* setAsActive= */ false);

        verify(mBackgroundTabPool).getAllPlaceholderTabIds();
        verify(mBackgroundTabPool).loadTabByPlaceholderId(101);
        verify(placeholderTab101).attachTab(eq(mNormalTabModel), eq(0));

        // Remaining tab 201 claimed and restored at end of restore
        verify(mBackgroundTabPool).claimTabIdsWithoutPlaceholders();
        verify(mBackgroundTabPool).loadTabByOriginalId(201);
        verify(remainingTab201).attachTab(eq(mNormalTabModel), eq(1));

        // Calling restoreTab with 201 should be ignored because it is in mSeenTabIds
        TabRestoreDetails details201 =
                new TabRestoreDetails(201, 1, TriState.FALSE, "https://example.com/", false);
        mPersistentStore.restoreTab(details201, null, /* setAsActive= */ false);
        verify(mNormalTabCreator, never()).createNewTab(any(), eq(201), any(), anyInt());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.GLIC_BACKGROUND_ACTUATION,
        ChromeFeatureList.ANDROID_TAB_DECLUTTER_DEDUPE_TAB_IDS_KILL_SWITCH
    })
    public void testRestoreTab_backgroundPlaceholderSetAsActive_selectsRestoredTabId() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Set.of(101));
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders())
                .thenReturn(Collections.emptySet());

        TabState placeholderState = new TabState();
        BackgroundPoolTab placeholderTab101 = mock(BackgroundPoolTab.class);
        Tab restoredOriginalTab = mock(Tab.class);
        when(restoredOriginalTab.getId()).thenReturn(555);
        when(mBackgroundTabPool.loadTabByPlaceholderId(101)).thenReturn(placeholderTab101);
        when(placeholderTab101.attachTab(eq(mNormalTabModel), eq(0), eq(placeholderState)))
                .thenReturn(restoredOriginalTab);

        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mNormalTabModel.getTabById(555)).thenReturn(restoredOriginalTab);
        when(mNormalTabModel.indexOf(restoredOriginalTab)).thenReturn(1);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        TabPersistentStore.TabPersistentStoreObserver observer =
                mock(TabPersistentStore.TabPersistentStoreObserver.class);
        mPersistentStore.addObserver(observer);

        RobolectricUtil.runAllBackgroundAndUi();
        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        HistogramWatcher urlMatchWatcher =
                HistogramWatcher.newBuilder().expectNoRecords("Tabs.TabRestoreUrlMatch").build();
        TabRestoreDetails details101 =
                new TabRestoreDetails(101, 1, TriState.FALSE, "https://example.com/", false);
        mPersistentStore.restoreTab(details101, placeholderState, /* setAsActive= */ true);

        verify(mNormalTabModel).setIndex(1, TabSelectionType.FROM_USER);
        verify(observer, times(1)).onActiveTabLoaded(false);
        urlMatchWatcher.assertExpected();

        // Verify mNormalTabsRestored recorded (originalIndex=1 -> tabId=555): restoring an earlier
        // tab resolves its insertion index via the recorded tab ID (mocked at index 1) instead of
        // defaulting to 0 when the map is empty.
        Tab tab0 = mock(Tab.class);
        when(mNormalTabCreator.createNewTab(any(), eq(TabLaunchType.FROM_RESTORE), any(), eq(1)))
                .thenReturn(tab0);
        TabRestoreDetails details100 =
                new TabRestoreDetails(100, 0, TriState.FALSE, "https://iana.org/", false);
        mPersistentStore.restoreTab(details100, null, /* setAsActive= */ false);
        verify(mNormalTabCreator).createNewTab(any(), eq(TabLaunchType.FROM_RESTORE), any(), eq(1));

        // A torn-shutdown entry for the already-restored original tab (555) must be skipped.
        TabRestoreDetails details555 =
                new TabRestoreDetails(555, 2, TriState.FALSE, "https://example.com/", false);
        mPersistentStore.restoreTab(details555, new TabState(), /* setAsActive= */ false);
        verify(mNormalTabCreator, never()).createFrozenTab(any(), eq(555), anyInt(), anyInt());

        // A duplicate placeholder entry (101) must also be skipped.
        mPersistentStore.restoreTab(details101, new TabState(), /* setAsActive= */ false);
        verify(mBackgroundTabPool, times(1)).loadTabByPlaceholderId(101);
        verify(mNormalTabCreator, never()).createFrozenTab(any(), eq(101), anyInt(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testRestoreTabs_afterLoadState_emptyPlaceholderTabs_doesNotAssert() {
        BackgroundTabPoolManager.setPoolForTesting(mBackgroundTabPool);
        when(mBackgroundTabPool.getAllPlaceholderTabIds()).thenReturn(Collections.emptySet());
        when(mBackgroundTabPool.claimTabIdsWithoutPlaceholders()).thenReturn(Set.of(201));
        when(mBackgroundTabPool.getLiveTab(201)).thenReturn(null);

        BackgroundPoolTab remainingTab = mock(BackgroundPoolTab.class);
        Tab restoredTab = mock(Tab.class);
        when(restoredTab.getId()).thenReturn(201);
        when(mBackgroundTabPool.loadTabByOriginalId(201)).thenReturn(remainingTab);
        when(mNormalTabModel.getCount()).thenReturn(0).thenReturn(1);
        when(remainingTab.attachTab(eq(mNormalTabModel), eq(1))).thenReturn(restoredTab);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        // Ensure mPrefetchTabListTask completes.
        RobolectricUtil.runAllBackgroundAndUi();

        // Simulate startup: loadState is called first, which claims non-placeholder tabs.
        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        // Prior to the fix, restoreTabs would see mBackgroundTabIds.isEmpty() == true,
        // re-enter background tab initialization, and fail: assert
        // mRemainingBackgroundTabIds.isEmpty().
        mPersistentStore.restoreTabs(/* setActiveTab= */ false);

        // Verify remaining tabs were claimed once during loadState and attached at end of restore.
        verify(mBackgroundTabPool).claimTabIdsWithoutPlaceholders();
        verify(mBackgroundTabPool).loadTabByOriginalId(201);
        verify(remainingTab).attachTab(eq(mNormalTabModel), eq(1));
        verify(mBackgroundTabPool).cleanupPostRestore();
    }

    @Test
    @Feature("TabPersistentStore")
    public void testRestoreTab_nullTabState_setsRendererInitiatedAndOpaqueOrigin() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        Tab fallbackTab = mock(Tab.class);
        when(fallbackTab.getId()).thenReturn(1);
        when(mNormalTabCreator.createNewTab(any(), eq(TabLaunchType.FROM_RESTORE), isNull(), eq(0)))
                .thenReturn(fallbackTab);

        TabRestoreDetails details =
                new TabRestoreDetails(1, 0, TriState.FALSE, REGULAR_TAB_STRING_1, false);
        mPersistentStore.restoreTab(details, null, false);

        ArgumentCaptor<LoadUrlParams> paramsCaptor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mNormalTabCreator)
                .createNewTab(
                        paramsCaptor.capture(), eq(TabLaunchType.FROM_RESTORE), isNull(), eq(0));
        LoadUrlParams params = paramsCaptor.getValue();
        assertEquals(REGULAR_TAB_STRING_1, params.getUrl());
        assertTrue(params.getIsRendererInitiated());
        assertNotNull(params.getInitiatorOrigin());
        assertTrue(params.getInitiatorOrigin().isOpaque());
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testSaveState_authoritativeTabbedStoreWritesActiveTabPrefs() {
        setupSaveStateActiveTabPrefsTest(/* activeTabId= */ 42, REGULAR_TAB_STRING_1);
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        assertNotNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());

        mPersistentStore.saveState();

        assertEquals(
                42,
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, Tab.INVALID_TAB_ID));
        assertEquals(
                ActiveTabState.OTHER,
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                                ActiveTabState.EMPTY));
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testSaveState_authoritativeArchivedStoreDoesNotWriteActiveTabPrefs() {
        setupSaveStateActiveTabPrefsTest(/* activeTabId= */ 42, REGULAR_TAB_STRING_1);
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.ARCHIVED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());

        mPersistentStore.saveState();

        assertEquals(
                999,
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, Tab.INVALID_TAB_ID));
        assertEquals(
                ActiveTabState.NTP,
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                                ActiveTabState.EMPTY));
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testSaveState_authoritativeCustomStoreDoesNotWriteActiveTabPrefs() {
        setupSaveStateActiveTabPrefsTest(/* activeTabId= */ 42, REGULAR_TAB_STRING_1);
        when(mTabModelSelector.getModels())
                .thenReturn(List.of(mNormalTabModel, mIncognitoTabModel));
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.CUSTOM,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());

        mPersistentStore.saveState();

        assertEquals(
                999,
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, Tab.INVALID_TAB_ID));
        assertEquals(
                ActiveTabState.NTP,
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                                ActiveTabState.EMPTY));
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testSaveState_nonAuthoritativeTabbedStoreDoesNotWriteActiveTabPrefs() {
        setupSaveStateActiveTabPrefsTest(/* activeTabId= */ 42, REGULAR_TAB_STRING_1);
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ false,
                        /* recordLegacyTabCountMetrics= */ true);

        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());

        mPersistentStore.saveState();

        assertEquals(
                999,
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, Tab.INVALID_TAB_ID));
        assertEquals(
                ActiveTabState.NTP,
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                                ActiveTabState.EMPTY));
    }

    @Test
    @Feature("TabPersistentStore")
    @DisableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testSaveState_featureDisabled_nonTabbedStoreWritesActiveTabPrefs() {
        setupSaveStateActiveTabPrefsTest(/* activeTabId= */ 42, REGULAR_TAB_STRING_1);
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.ARCHIVED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        assertNotNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());

        mPersistentStore.saveState();

        assertEquals(
                42,
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, Tab.INVALID_TAB_ID));
        assertEquals(
                ActiveTabState.OTHER,
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                                ActiveTabState.EMPTY));
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testSaveState_activeTabClosing_writesFallbackNonClosingActiveTabPrefs() {
        when(mNormalTabModel.getCount()).thenReturn(2);
        when(mNormalTabModel.index()).thenReturn(1);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mIncognitoTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);

        Tab nonClosingTab = mock(Tab.class);
        UserDataHost nonClosingUserDataHost = new UserDataHost();
        when(nonClosingTab.getUserDataHost()).thenReturn(nonClosingUserDataHost);
        TabStateAttributesRegistry.createAttributesForTab(
                nonClosingTab, TabPersistentStoreImpl.class, TabCreationState.FROZEN_ON_RESTORE);
        when(nonClosingTab.getId()).thenReturn(10);
        when(nonClosingTab.getUrl()).thenReturn(new GURL(REGULAR_TAB_STRING_1));
        when(nonClosingTab.isClosing()).thenReturn(false);

        Tab closingActiveTab = mock(Tab.class);
        UserDataHost closingUserDataHost = new UserDataHost();
        when(closingActiveTab.getUserDataHost()).thenReturn(closingUserDataHost);
        TabStateAttributesRegistry.createAttributesForTab(
                closingActiveTab, TabPersistentStoreImpl.class, TabCreationState.FROZEN_ON_RESTORE);
        when(closingActiveTab.getId()).thenReturn(20);
        when(closingActiveTab.getUrl()).thenReturn(new GURL(getOriginalNativeNtpUrl()));
        when(closingActiveTab.isClosing()).thenReturn(true);

        when(mNormalTabModel.getTabAtChecked(0)).thenReturn(nonClosingTab);
        when(mNormalTabModel.getTabAtChecked(1)).thenReturn(closingActiveTab);
        when(mNormalTabModel.iterator())
                .thenAnswer(inv -> List.of(nonClosingTab, closingActiveTab).iterator());

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.saveState();

        assertEquals(
                10,
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, Tab.INVALID_TAB_ID));
        assertEquals(
                ActiveTabState.OTHER,
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                                ActiveTabState.EMPTY));
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testSaveState_emptyTabModel_writesInvalidTabIdAndEmptyState() {
        when(mNormalTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mIncognitoTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);
        when(mNormalTabModel.iterator()).thenAnswer(inv -> List.<Tab>of().iterator());

        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, 999);
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                        ActiveTabState.NTP);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);

        mPersistentStore.saveState();

        assertEquals(
                Tab.INVALID_TAB_ID,
                ChromeSharedPreferences.getInstance()
                        .readInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, 999));
        assertEquals(
                ActiveTabState.EMPTY,
                ChromeSharedPreferences.getInstance()
                        .readInt(
                                ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                                ActiveTabState.NTP));
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testRestoreTab_authoritativeTabbedStoreUsesPrefetchedActiveTabState() {
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, 42);
        TabState prefetchedTabState = new TabState();
        prefetchedTabState.contentsState = new WebContentsState(ByteBuffer.allocateDirect(10), 1);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        BackgroundOnlyAsyncTask<@Nullable TabState> prefetchTask =
                new BackgroundOnlyAsyncTask<>() {
                    @Override
                    protected @Nullable TabState doInBackground() {
                        return prefetchedTabState;
                    }
                };
        prefetchTask.executeOnExecutor(BackgroundOnlyAsyncTask.THREAD_POOL_EXECUTOR);
        RobolectricUtil.runAllBackgroundAndUi();
        mPersistentStore.mPrefetchTabStateActiveTabTask = prefetchTask;
        mPersistentStore.mPrefetchedActiveTabId = 42;

        TabRestoreDetails details =
                new TabRestoreDetails(42, 0, TriState.FALSE, REGULAR_TAB_STRING_1, false);
        mPersistentStore.addTabToRestoreForTesting(details);

        mPersistentStore.restoreTabStateForId(42);

        verify(mNormalTabCreator)
                .createFrozenTab(
                        eq(prefetchedTabState), eq(42), eq(0), eq(TabLaunchType.FROM_RESTORE));
        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testRestoreTabs_unfinishedPrefetchTask_fallsBackToDirectRestoreAndCancels() {
        AsyncTask<@Nullable TabState> prefetchTask =
                setupActiveTabRestoreWithPrefetch(/* prefetchedTabId= */ 42);
        assertEquals(AsyncTask.Status.RUNNING, prefetchTask.getStatus());

        mPersistentStore.restoreTabs(/* setActiveTab= */ true);

        verify(mNormalTabCreator)
                .createFrozenTab(
                        argThat(state -> REGULAR_TAB_STRING_1.equals(state.url.getSpec())),
                        eq(42),
                        eq(0),
                        eq(TabLaunchType.FROM_RESTORE));
        assertTrue(prefetchTask.isCancelled());
        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());

        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testRestoreTabs_cancelledPrefetchTask_fallsBackWithoutException() {
        AsyncTask<@Nullable TabState> prefetchTask =
                setupActiveTabRestoreWithPrefetch(/* prefetchedTabId= */ 42);
        prefetchTask.cancel(/* mayInterruptIfRunning= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(AsyncTask.Status.FINISHED, prefetchTask.getStatus());
        assertTrue(prefetchTask.isCancelled());

        mPersistentStore.restoreTabs(/* setActiveTab= */ true);

        verify(mNormalTabCreator)
                .createFrozenTab(
                        argThat(state -> REGULAR_TAB_STRING_1.equals(state.url.getSpec())),
                        eq(42),
                        eq(0),
                        eq(TabLaunchType.FROM_RESTORE));
        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testDestroy_cancelsAndClearsPrefetchActiveTabTask() {
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, 42);
        mPersistentStore = createAuthoritativeTabbedStore();

        AsyncTask<@Nullable TabState> prefetchTask =
                mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting();
        assertNotNull(prefetchTask);

        mPersistentStore.destroy();

        assertTrue(prefetchTask.isCancelled());
        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testLoadNextTabs_unconsumedPrefetchTask_cancelledAndClearedOnCompletion() {
        AsyncTask<@Nullable TabState> prefetchTask =
                setupActiveTabRestoreWithPrefetch(/* prefetchedTabId= */ 999);

        mPersistentStore.restoreTabs(/* setActiveTab= */ true);

        assertTrue(prefetchTask.isCancelled());
        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testLoadState_cancelsPrefetchTaskOnlyWhenActiveTabMissingFromMetadata()
            throws Exception {
        TabModelSelectorMetadata metadata =
                new TabModelSelectorMetadata(
                        new TabMetadataFileManager.TabModelMetadata(0),
                        new TabMetadataFileManager.TabModelMetadata(TabModel.INVALID_TAB_INDEX));
        metadata.normalModelMetadata.ids.add(42);
        metadata.normalModelMetadata.urls.add(REGULAR_TAB_STRING_1);

        File stateFile =
                new File(
                        mTemporaryFolder.getRoot(),
                        TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "state_files_yay");
        TabMetadataFileManager.saveListToFile(stateFile, metadata);

        // When the prefetched active tab ID is present in metadata, loadState() retains the task.
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, 42);
        mPersistentStore = createAuthoritativeTabbedStore();
        AsyncTask<@Nullable TabState> retainedTask =
                mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting();
        assertNotNull(retainedTask);
        RobolectricUtil.runAllBackgroundAndUi();

        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        assertFalse(retainedTask.isCancelled());
        assertEquals(retainedTask, mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());
        mPersistentStore.destroy();

        // When the prefetched active tab ID is missing from metadata, loadState() cancels and
        // clears the task immediately without waiting for restoreTabs().
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, 999);
        mPersistentStore = createAuthoritativeTabbedStore();
        AsyncTask<@Nullable TabState> staleTask =
                mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting();
        assertNotNull(staleTask);
        RobolectricUtil.runAllBackgroundAndUi();

        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        assertTrue(staleTask.isCancelled());
        assertNull(mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting());
    }

    private TabPersistentStoreImpl createAuthoritativeTabbedStore() {
        return new TabPersistentStoreImpl(
                TabOrchestratorType.TABBED,
                mPersistencePolicy,
                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                mTabModelSelector,
                mTabCreatorManager,
                mTabWindowManager,
                mSessionStateCryptor,
                /* isAuthoritative= */ true,
                /* recordLegacyTabCountMetrics= */ true);
    }

    private AsyncTask<@Nullable TabState> setupActiveTabRestoreWithPrefetch(
            @TabId int prefetchedTabId) {
        setupTabStateForActiveTabRestore(/* tabId= */ 42, REGULAR_TAB_STRING_1);
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, prefetchedTabId);

        mPersistentStore = createAuthoritativeTabbedStore();
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.addTabToRestoreForTesting(
                new TabRestoreDetails(42, 0, TriState.FALSE, REGULAR_TAB_STRING_1, false));

        AsyncTask<@Nullable TabState> prefetchTask =
                mPersistentStore.getPrefetchTabStateActiveTabTaskForTesting();
        assertNotNull(prefetchTask);
        return prefetchTask;
    }

    private void setupTabStateForActiveTabRestore(@TabId int tabId, String url) {
        TabState state = new TabState();
        state.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        state.url = new GURL(url);
        TabStateFileManager.saveStateInternal(
                TabStateFileManager.getTabStateFile(
                        mTemporaryFolder.getRoot(),
                        tabId,
                        /* encrypted= */ false,
                        /* isFlatbuffer= */ true),
                state,
                /* encrypted= */ false,
                mSessionStateCryptor);

        Tab restoredTab = mock(Tab.class);
        when(restoredTab.getId()).thenReturn(tabId);
        when(restoredTab.getUrl()).thenReturn(new GURL(url));
        when(mNormalTabCreator.createFrozenTab(
                        any(TabState.class), eq(tabId), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenReturn(restoredTab);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mNormalTabModel.getTabById(tabId)).thenReturn(restoredTab);
        when(mNormalTabModel.indexOf(restoredTab)).thenReturn(0);
    }

    @Test
    @Feature("TabPersistentStore")
    @EnableFeatures(ChromeFeatureList.ANDROID_TAB_PERSISTENT_STORE_ACTIVE_TAB_PREFS)
    public void testRestoreTab_nonTabbedStoreSkipsActiveTabPrefAndPrefetchTask() {
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, 42);
        TabState prefetchedTabState = new TabState();
        prefetchedTabState.contentsState = new WebContentsState(ByteBuffer.allocateDirect(10), 1);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.ARCHIVED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.initializeRestoreVars(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);

        BackgroundOnlyAsyncTask<@Nullable TabState> prefetchTask =
                new BackgroundOnlyAsyncTask<>() {
                    @Override
                    protected @Nullable TabState doInBackground() {
                        return prefetchedTabState;
                    }
                };
        prefetchTask.executeOnExecutor(BackgroundOnlyAsyncTask.THREAD_POOL_EXECUTOR);
        RobolectricUtil.runAllBackgroundAndUi();
        mPersistentStore.mPrefetchTabStateActiveTabTask = prefetchTask;
        mPersistentStore.mPrefetchedActiveTabId = 42;

        TabRestoreDetails details =
                new TabRestoreDetails(42, 0, TriState.FALSE, REGULAR_TAB_STRING_1, false);
        mPersistentStore.addTabToRestoreForTesting(details);

        mPersistentStore.restoreTabStateForId(42);

        verify(mNormalTabCreator, never())
                .createFrozenTab(eq(prefetchedTabState), eq(42), eq(0), anyInt());
    }

    private void setupSaveStateActiveTabPrefsTest(@TabId int activeTabId, String activeTabUrl) {
        when(mNormalTabModel.getCount()).thenReturn(1);
        when(mNormalTabModel.index()).thenReturn(0);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mIncognitoTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);
        Tab activeTab = mock(Tab.class);
        UserDataHost activeTabUserDataHost = new UserDataHost();
        when(activeTab.getUserDataHost()).thenReturn(activeTabUserDataHost);
        TabStateAttributesRegistry.createAttributesForTab(
                activeTab, TabPersistentStoreImpl.class, TabCreationState.FROZEN_ON_RESTORE);
        when(activeTab.getId()).thenReturn(activeTabId);
        when(activeTab.getUrl()).thenReturn(new GURL(activeTabUrl));
        when(mNormalTabModel.getTabAtChecked(0)).thenReturn(activeTab);
        when(mNormalTabModel.getTabAt(0)).thenReturn(activeTab);
        when(mNormalTabModel.iterator()).thenAnswer(inv -> List.of(activeTab).iterator());

        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.TABMODEL_ACTIVE_TAB_ID, 999);
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.APP_LAUNCH_LAST_KNOWN_ACTIVE_TAB_STATE,
                        ActiveTabState.NTP);
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSaveState_customStoreQueuesNonCurrentDirtyAndUntidyTabsInBothModels() {
        Tab normalBgTab = mock(Tab.class);
        UserDataHost normalBgHost = new UserDataHost();
        when(normalBgTab.getUserDataHost()).thenReturn(normalBgHost);
        when(normalBgTab.getId()).thenReturn(101);
        when(normalBgTab.getUrl()).thenReturn(new GURL(REGULAR_TAB_STRING_1));
        TabStateAttributesRegistry.createAttributesForTab(
                normalBgTab, TabPersistentStoreImpl.class, TabCreationState.LIVE_IN_BACKGROUND);

        Tab normalActiveTab = mock(Tab.class);
        UserDataHost normalActiveHost = new UserDataHost();
        when(normalActiveTab.getUserDataHost()).thenReturn(normalActiveHost);
        when(normalActiveTab.getId()).thenReturn(102);
        when(normalActiveTab.getUrl()).thenReturn(new GURL(RESTORE_TAB_STRING_1));
        TabStateAttributesRegistry.createAttributesForTab(
                normalActiveTab, TabPersistentStoreImpl.class, TabCreationState.LIVE_IN_FOREGROUND);

        Tab incognitoBgTab = mock(Tab.class);
        UserDataHost incognitoBgHost = new UserDataHost();
        when(incognitoBgTab.getUserDataHost()).thenReturn(incognitoBgHost);
        when(incognitoBgTab.getId()).thenReturn(201);
        when(incognitoBgTab.isIncognito()).thenReturn(true);
        when(incognitoBgTab.getUrl()).thenReturn(new GURL(INCOGNITO_TAB_STRING_1));
        TabStateAttributesRegistry.createAttributesForTab(
                incognitoBgTab, TabPersistentStoreImpl.class, TabCreationState.LIVE_IN_BACKGROUND);
        TabStateAttributesRegistry.getAttributesFor(incognitoBgTab, TabPersistentStoreImpl.class)
                .updateIsDirty(DirtinessState.DIRTY);

        TabState validState = new TabState();
        validState.contentsState = new WebContentsState(ByteBuffer.allocateDirect(4), 1);
        TabStateExtractor.setTabStateForTesting(101, validState);
        TabStateExtractor.setTabStateForTesting(102, validState);
        TabStateExtractor.setTabStateForTesting(201, validState);

        when(mNormalTabModel.getCount()).thenReturn(2);
        when(mNormalTabModel.index()).thenReturn(1);
        when(mNormalTabModel.iterator())
                .thenAnswer(inv -> List.of(normalBgTab, normalActiveTab).iterator());
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        when(mIncognitoTabModel.index()).thenReturn(TabList.INVALID_TAB_INDEX);
        when(mIncognitoTabModel.iterator()).thenAnswer(inv -> List.of(incognitoBgTab).iterator());
        when(mTabModelSelector.getModels())
                .thenReturn(List.of(mNormalTabModel, mIncognitoTabModel));

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.CUSTOM,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);

        mPersistentStore.saveState();

        assertEquals(
                DirtinessState.CLEAN,
                TabStateAttributesRegistry.getAttributesFor(
                                normalBgTab, TabPersistentStoreImpl.class)
                        .getDirtinessState());
        assertEquals(
                DirtinessState.CLEAN,
                TabStateAttributesRegistry.getAttributesFor(
                                normalActiveTab, TabPersistentStoreImpl.class)
                        .getDirtinessState());
        assertEquals(
                DirtinessState.CLEAN,
                TabStateAttributesRegistry.getAttributesFor(
                                incognitoBgTab, TabPersistentStoreImpl.class)
                        .getDirtinessState());
    }

    @Test
    @Feature("TabPersistentStore")
    public void testRestoreTabs_customStoreRestoresAllTabsSynchronouslyInOrder() {
        TabState openerState = new TabState();
        openerState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        openerState.url = new GURL(REGULAR_TAB_STRING_1);
        TabStateFileManager.saveStateInternal(
                TabStateFileManager.getTabStateFile(
                        mTemporaryFolder.getRoot(),
                        /* tabId= */ 101,
                        /* encrypted= */ false,
                        /* isFlatbuffer= */ true),
                openerState,
                /* encrypted= */ false,
                mSessionStateCryptor);

        TabState childState = new TabState();
        childState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        childState.url = new GURL(RESTORE_TAB_STRING_1);
        TabStateFileManager.saveStateInternal(
                TabStateFileManager.getTabStateFile(
                        mTemporaryFolder.getRoot(),
                        /* tabId= */ 102,
                        /* encrypted= */ false,
                        /* isFlatbuffer= */ true),
                childState,
                /* encrypted= */ false,
                mSessionStateCryptor);

        TabModelSelectorMetadata metadata =
                new TabModelSelectorMetadata(
                        new TabMetadataFileManager.TabModelMetadata(1),
                        new TabMetadataFileManager.TabModelMetadata(0));
        metadata.normalModelMetadata.ids.add(101);
        metadata.normalModelMetadata.urls.add(REGULAR_TAB_STRING_1);
        metadata.normalModelMetadata.ids.add(102);
        metadata.normalModelMetadata.urls.add(RESTORE_TAB_STRING_1);
        File stateFile =
                new File(
                        mTemporaryFolder.getRoot(),
                        TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "state_files_yay");
        TabMetadataFileManager.saveListToFile(stateFile, metadata);

        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.CUSTOM,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        RobolectricUtil.runAllBackgroundAndUi();

        Tab openerTab = mock(Tab.class);
        when(openerTab.getId()).thenReturn(101);
        when(openerTab.getUrl()).thenReturn(new GURL(REGULAR_TAB_STRING_1));
        Tab childTab = mock(Tab.class);
        when(childTab.getId()).thenReturn(102);
        when(childTab.getUrl()).thenReturn(new GURL(RESTORE_TAB_STRING_1));

        List<Tab> modelTabs = new ArrayList<>();
        when(mNormalTabCreator.createFrozenTab(
                        any(TabState.class), eq(102), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenAnswer(
                        inv -> {
                            modelTabs.add(0, childTab);
                            return childTab;
                        });
        when(mNormalTabCreator.createFrozenTab(
                        any(TabState.class), eq(101), eq(0), eq(TabLaunchType.FROM_RESTORE)))
                .thenAnswer(
                        inv -> {
                            modelTabs.add(0, openerTab);
                            return openerTab;
                        });
        when(mNormalTabModel.getCount()).thenAnswer(inv -> modelTabs.size());
        when(mNormalTabModel.getTabAt(anyInt()))
                .thenAnswer(inv -> modelTabs.get(inv.getArgument(0)));
        when(mNormalTabModel.getTabAtChecked(anyInt()))
                .thenAnswer(inv -> modelTabs.get(inv.getArgument(0)));
        when(mNormalTabModel.getTabById(101)).thenReturn(openerTab);
        when(mNormalTabModel.getTabById(102)).thenReturn(childTab);
        when(mNormalTabModel.indexOf(any()))
                .thenAnswer(inv -> modelTabs.indexOf(inv.getArgument(0)));
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);

        mPersistentStore.loadState(
                /* ignoreIncognitoFiles= */ false, /* ignoreRegularFiles= */ false);
        mPersistentStore.restoreTabs(/* setActiveTab= */ true);

        // Both tabs should be restored synchronously without needing
        // RobolectricUtil.runAllBackgroundAndUi().
        assertEquals(0, mPersistentStore.getRestoredTabCount());
        assertThat(modelTabs).containsExactly(openerTab, childTab).inOrder();
        verify(mNormalTabModel).setIndex(eq(0), anyInt());
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSaveState_cancelsQueuedSaveTabTask_savesSynchronously() {
        mPersistentStore = createArchivedPersistentStore();
        TabStateAttributes attributes = setupFrozenDirtyTab(mTab, 10);

        // Queue mTab; onPreExecute() clears dirtiness to CLEAN while doInBackground() is queued.
        mPersistentStore.addTabToSaveQueue(mTab);
        assertEquals(DirtinessState.CLEAN, attributes.getDirtinessState());
        assertTrue(mPersistentStore.isTabPendingSave(mTab));

        File tabStateFile = mPersistentStore.getTabStateFileForTesting(10, /* encrypted= */ false);
        assertFalse(tabStateFile.exists());

        // saveState() must cancel the queued task and still save mTab synchronously despite CLEAN.
        mPersistentStore.saveState();
        assertTrue(tabStateFile.exists());
        assertFalse(mPersistentStore.isTabPendingSave(mTab));

        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(tabStateFile.exists());
    }

    @Test
    @Feature("TabPersistentStore")
    public void testSaveState_awaitsRunningSaveTabTask_andSubsequentTaskNotClobbered()
            throws Exception {
        mPersistentStore = createArchivedPersistentStore();
        RobolectricUtil.runAllBackgroundAndUi();

        Tab tab2 = mock(Tab.class);
        setupFrozenDirtyTab(mTab, 11);
        setupFrozenDirtyTab(tab2, 12);

        File tab1File = mPersistentStore.getTabStateFileForTesting(11, /* encrypted= */ false);
        runActionWhileBackgroundTaskBlockedInStateDir(
                tab1File,
                () -> mPersistentStore.addTabToSaveQueue(mTab),
                () -> mPersistentStore.saveState());
        assertFalse(mPersistentStore.isTabPendingSave(mTab));

        // Queue tab2 so mSaveTabTask becomes task2, then idle only the UI looper so task1's
        // cancelled completion callback runs before task2's background work executes.
        mPersistentStore.addTabToSaveQueue(tab2);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertTrue(mPersistentStore.isTabPendingSave(tab2));

        RobolectricUtil.runAllBackgroundAndUi();
        File tab2File = mPersistentStore.getTabStateFileForTesting(12, /* encrypted= */ false);
        assertTrue(tab2File.exists());
        assertFalse(mPersistentStore.isTabPendingSave(tab2));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testDestroy_awaitsRunningSaveTabTask() throws Exception {
        mPersistentStore = createArchivedPersistentStore();
        RobolectricUtil.runAllBackgroundAndUi();

        setupFrozenDirtyTab(mTab, 11);

        File tab1File = mPersistentStore.getTabStateFileForTesting(11, /* encrypted= */ false);
        runActionWhileBackgroundTaskBlockedInStateDir(
                tab1File,
                () -> mPersistentStore.addTabToSaveQueue(mTab),
                () -> mPersistentStore.destroy());
    }

    @Test
    @Feature("TabPersistentStore")
    public void testDestroy_awaitsRunningMigrateTabTask() throws Exception {
        mPersistentStore = createArchivedPersistentStore();
        RobolectricUtil.runAllBackgroundAndUi();

        setupFrozenDirtyTab(mTab, 11);

        File migratedFile =
                TabStateFileManager.getTabStateFile(
                        mTemporaryFolder.getRoot(),
                        11,
                        /* encrypted= */ false,
                        /* isFlatbuffer= */ true);
        runActionWhileBackgroundTaskBlockedInStateDir(
                migratedFile,
                () -> {
                    TabPersistentStoreImpl.MigrateTabTask task =
                            mPersistentStore.new MigrateTabTask(mTab, /* numMigration= */ 1);
                    mPersistentStore.setMigrateTabTaskForTesting(task);
                    task.executeOnTaskRunner(mPersistentStore.getTaskRunnerForTesting());
                },
                () -> mPersistentStore.destroy());
    }

    private void runActionWhileBackgroundTaskBlockedInStateDir(
            File expectedOutputFile, Runnable startTask, Runnable mainThreadAction)
            throws Exception {
        File stateDir = mTemporaryFolder.getRoot();
        CountDownLatch enteredTask = new CountDownLatch(1);
        CountDownLatch allowTaskFinish = new CountDownLatch(1);
        AtomicBoolean pausedOnce = new AtomicBoolean();
        when(mPersistencePolicy.getOrCreateStateDirectory())
                .thenAnswer(
                        _ -> {
                            if (pausedOnce.compareAndSet(false, true)) {
                                enteredTask.countDown();
                                assertTrue(allowTaskFinish.await(5, TimeUnit.SECONDS));
                            }
                            return stateDir;
                        });

        startTask.run();
        Thread bgThread = new Thread(RobolectricUtil::runOneBackgroundTask);
        bgThread.start();
        AtomicBoolean sawMainBlockedBeforeWrite = new AtomicBoolean();
        try {
            assertTrue(enteredTask.await(5, TimeUnit.SECONDS));
            assertFalse(expectedOutputFile.exists());

            // Release the background task once the main thread blocks inside cancelOrWait().
            Thread mainThread = Thread.currentThread();
            Thread releaser =
                    new Thread(
                            () -> {
                                long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
                                while (System.nanoTime() < deadline) {
                                    if (mainThread.getState() == Thread.State.BLOCKED
                                            && Arrays.stream(mainThread.getStackTrace())
                                                    .anyMatch(
                                                            e ->
                                                                    "cancelOrWait"
                                                                            .equals(
                                                                                    e
                                                                                            .getMethodName()))) {
                                        sawMainBlockedBeforeWrite.set(!expectedOutputFile.exists());
                                        break;
                                    }
                                    try {
                                        Thread.sleep(5);
                                    } catch (InterruptedException e) {
                                        Thread.currentThread().interrupt();
                                        break;
                                    }
                                }
                                allowTaskFinish.countDown();
                            });
            releaser.start();

            mainThreadAction.run();
            releaser.join(5000);
            assertFalse(releaser.isAlive());
        } finally {
            allowTaskFinish.countDown();
            bgThread.join(5000);
            assertFalse(bgThread.isAlive());
        }
        assertTrue(sawMainBlockedBeforeWrite.get());
        assertTrue(expectedOutputFile.exists());
    }

    private TabPersistentStoreImpl createArchivedPersistentStore() {
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        return new TabPersistentStoreImpl(
                TabOrchestratorType.ARCHIVED,
                mPersistencePolicy,
                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                mTabModelSelector,
                mTabCreatorManager,
                mTabWindowManager,
                mSessionStateCryptor,
                /* isAuthoritative= */ true,
                /* recordLegacyTabCountMetrics= */ false);
    }

    private TabStateAttributes setupFrozenDirtyTab(Tab tab, @TabId int tabId) {
        when(tab.getId()).thenReturn(tabId);
        when(tab.getUrl()).thenReturn(new GURL(REGULAR_TAB_STRING_1));
        when(tab.isInitialized()).thenReturn(true);
        UserDataHost userDataHost = new UserDataHost();
        when(tab.getUserDataHost()).thenReturn(userDataHost);
        TabState tabState = new TabState();
        tabState.contentsState = new WebContentsState(ByteBuffer.allocateDirect(4), 1);
        TabStateExtractor.setTabStateForTesting(tabId, tabState);
        TabStateAttributesRegistry.createAttributesForTab(
                tab, TabPersistentStoreImpl.class, TabCreationState.FROZEN_ON_RESTORE);
        TabStateAttributes attributes =
                TabStateAttributesRegistry.getAttributesFor(tab, TabPersistentStoreImpl.class);
        attributes.setStateForTesting(DirtinessState.DIRTY);
        return attributes;
    }

    @Test
    @Feature("TabPersistentStore")
    public void testResumeSaveTabList_runsPendingRunnableOnDestroy() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        TabPersistentStore.TabPersistentStoreObserver observer =
                mock(TabPersistentStore.TabPersistentStoreObserver.class);
        mPersistentStore.addObserver(observer);
        RobolectricUtil.runAllBackgroundAndUi();
        mPersistentStore.onNativeLibraryReady();
        verify(mNormalTabModel).addObserver(mTabModelObserverCaptor.capture());

        String metadataFileName =
                TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "state_files_yay";
        File metadataFile = new File(mTemporaryFolder.getRoot(), metadataFileName);
        TabMetadataFileManager.TabModelMetadata initialNormalMetadata =
                new TabMetadataFileManager.TabModelMetadata(0);
        initialNormalMetadata.ids.add(RESTORE_TAB_ID_1);
        initialNormalMetadata.urls.add(RESTORE_TAB_STRING_1);
        initialNormalMetadata.ids.add(RESTORE_TAB_ID_2);
        initialNormalMetadata.urls.add(RESTORE_TAB_STRING_2);
        TabMetadataFileManager.saveListToFile(
                metadataFile,
                new TabModelSelectorMetadata(
                        initialNormalMetadata,
                        new TabMetadataFileManager.TabModelMetadata(TabModel.INVALID_TAB_INDEX)));

        // Simulate a non-empty source window where RESTORE_TAB_ID_2 is moved out while
        // RESTORE_TAB_ID_1 remains.
        Tab remainingTab = mock(Tab.class);
        when(remainingTab.getId()).thenReturn(RESTORE_TAB_ID_1);
        when(remainingTab.getUrl()).thenReturn(new GURL(RESTORE_TAB_STRING_1));
        when(mNormalTabModel.getCount()).thenReturn(1);
        when(mNormalTabModel.index()).thenReturn(0);
        when(mNormalTabModel.getTabAt(0)).thenReturn(remainingTab);
        when(mNormalTabModel.iterator())
                .thenAnswer(inv -> Collections.singletonList(remainingTab).iterator());
        when(mIncognitoTabModel.index()).thenReturn(TabModel.INVALID_TAB_INDEX);

        mPersistentStore.pauseSaveTabList();
        mTabModelObserverCaptor.getValue().tabRemoved(mTab);

        AtomicInteger runCount = new AtomicInteger(0);
        SparseBooleanArray tabIdsWhenCallbackRan = new SparseBooleanArray();
        mPersistentStore.resumeSaveTabList(
                () -> {
                    try (DataInputStream stream =
                            new DataInputStream(new FileInputStream(metadataFile))) {
                        TabMetadataFileManager.readSavedMetadataFile(
                                stream, /* callback= */ null, tabIdsWhenCallbackRan);
                    } catch (IOException e) {
                        throw new AssertionError(e);
                    }
                    runCount.incrementAndGet();
                });

        // Simulate source window closing / store destruction before async SaveListTask completes.
        mPersistentStore.destroy();
        AtomicInteger postDestroyInFlightRunCount = new AtomicInteger(0);
        mPersistentStore.resumeSaveTabList(postDestroyInFlightRunCount::incrementAndGet);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(0, runCount.get());
        assertEquals(0, postDestroyInFlightRunCount.get());
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(1, tabIdsWhenCallbackRan.size());
        assertTrue(tabIdsWhenCallbackRan.get(RESTORE_TAB_ID_1));
        assertFalse(tabIdsWhenCallbackRan.get(RESTORE_TAB_ID_2));
        assertEquals(
                "Pending resumeSaveTabList runnable should run once even if store is destroyed"
                        + " before SaveListTask completes.",
                1,
                runCount.get());
        assertEquals(1, postDestroyInFlightRunCount.get());
        verify(observer, never()).onMetadataSavedAsynchronously();

        // Calling resumeSaveTabList after destroy should also post the runnable to the UI thread.
        mPersistentStore.resumeSaveTabList(runCount::incrementAndGet);
        assertEquals(1, runCount.get());
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(2, runCount.get());
    }

    @Test
    @Feature("TabPersistentStore")
    public void testResumeSaveTabList_runsPendingRunnableOnSaveState() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        mPersistentStore.onNativeLibraryReady();
        verify(mNormalTabModel).addObserver(mTabModelObserverCaptor.capture());

        UserDataHost userDataHost = new UserDataHost();
        when(mTab.getUserDataHost()).thenReturn(userDataHost);
        TabState tabState = new TabState();
        tabState.contentsState = new WebContentsState(ByteBuffer.allocateDirect(4), 1);
        TabStateExtractor.setTabStateForTesting(0, tabState);
        TabStateAttributesRegistry.createAttributesForTab(
                mTab, TabPersistentStoreImpl.class, TabCreationState.LIVE_IN_FOREGROUND);
        TabStateAttributesRegistry.getAttributesFor(mTab, TabPersistentStoreImpl.class)
                .updateIsDirty(DirtinessState.UNTIDY);
        when(mNormalTabModel.getCount()).thenReturn(1);
        when(mNormalTabModel.index()).thenReturn(0);
        when(mNormalTabModel.getTabAt(0)).thenReturn(mTab);

        mPersistentStore.pauseSaveTabList();
        mTabModelObserverCaptor.getValue().tabRemoved(mTab);

        StrictMode.ThreadPolicy previousPolicy = StrictMode.getThreadPolicy();
        StrictMode.ThreadPolicy strictPolicy =
                new StrictMode.ThreadPolicy.Builder().detectDiskWrites().build();
        AtomicInteger runCount = new AtomicInteger(0);
        AtomicBoolean flushedAndPolicyRestored = new AtomicBoolean(false);
        mPersistentStore.resumeSaveTabList(
                () -> {
                    boolean tabFlushed =
                            TabStateAttributesRegistry.getAttributesFor(
                                                    mTab, TabPersistentStoreImpl.class)
                                            .getDirtinessState()
                                    == DirtinessState.CLEAN;
                    boolean policyRestored =
                            StrictMode.getThreadPolicy().toString().equals(strictPolicy.toString());
                    flushedAndPolicyRestored.set(tabFlushed && policyRestored);
                    runCount.incrementAndGet();
                });
        assertEquals(0, runCount.get());

        // The synchronous save cancels the in-flight SaveListTask.
        StrictMode.setThreadPolicy(strictPolicy);
        try {
            mPersistentStore.saveState();
        } finally {
            StrictMode.setThreadPolicy(previousPolicy);
        }
        assertEquals(1, runCount.get());
        assertTrue(
                "Callback should run after mTabsToSave flushes and StrictMode is restored.",
                flushedAndPolicyRestored.get());

        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, runCount.get());
    }

    @Test
    public void testSaveTabTask_IncognitoInitializesGcmKeyBeforeBackgroundTasksDrain() {
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);

        // An incognito tab without WebContentsState must not initialize a GCM key.
        Tab emptyIncognitoTab = mock(Tab.class);
        when(emptyIncognitoTab.getId()).thenReturn(98);
        when(emptyIncognitoTab.isIncognito()).thenReturn(true);
        when(emptyIncognitoTab.getUrl()).thenReturn(new GURL(INCOGNITO_TAB_STRING_1));
        when(emptyIncognitoTab.getUserDataHost()).thenReturn(new UserDataHost());
        TabStateAttributesRegistry.createAttributesForTab(
                emptyIncognitoTab,
                TabPersistentStoreImpl.class,
                TabCreationState.FROZEN_ON_RESTORE);
        TabStateAttributesRegistry.getAttributesFor(emptyIncognitoTab, TabPersistentStoreImpl.class)
                .setStateForTesting(DirtinessState.DIRTY);
        TabStateExtractor.setTabStateForTesting(98, new TabState());
        mPersistentStore.addTabToSaveQueue(emptyIncognitoTab);
        verify(mSequencedTaskRunner).execute(any(), any());
        reset(mSequencedTaskRunner);

        Bundle emptyBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(emptyBundle);
        assertFalse(new SessionStateCryptor().restoreFromBundle(emptyBundle));

        // Reset store with a valid incognito TabState; SaveTabTask#onPreExecute() must initialize
        // the GCM key synchronously before the mock SequencedTaskRunner runs doInBackground().
        mPersistentStore =
                new TabPersistentStoreImpl(
                        TabOrchestratorType.TABBED,
                        mPersistencePolicy,
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        mTabModelSelector,
                        mTabCreatorManager,
                        mTabWindowManager,
                        mSessionStateCryptor,
                        /* isAuthoritative= */ true,
                        /* recordLegacyTabCountMetrics= */ true);
        mPersistentStore.setSequencedTaskRunnerForTesting(mSequencedTaskRunner);

        Tab incognitoTab = mock(Tab.class);
        when(incognitoTab.getId()).thenReturn(99);
        when(incognitoTab.isIncognito()).thenReturn(true);
        when(incognitoTab.getUrl()).thenReturn(new GURL(INCOGNITO_TAB_STRING_1));
        when(incognitoTab.getUserDataHost()).thenReturn(new UserDataHost());
        TabStateAttributesRegistry.createAttributesForTab(
                incognitoTab, TabPersistentStoreImpl.class, TabCreationState.FROZEN_ON_RESTORE);
        TabStateAttributesRegistry.getAttributesFor(incognitoTab, TabPersistentStoreImpl.class)
                .setStateForTesting(DirtinessState.DIRTY);
        TabState validState = new TabState();
        validState.contentsState =
                new WebContentsState(
                        ByteBuffer.allocateDirect(4),
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        TabStateExtractor.setTabStateForTesting(99, validState);

        mPersistentStore.addTabToSaveQueue(incognitoTab);
        verify(mSequencedTaskRunner).execute(any(), any());
        Bundle savedBundle = new Bundle();
        mSessionStateCryptor.saveToBundle(savedBundle);
        assertTrue(new SessionStateCryptor().restoreFromBundle(savedBundle));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testLoadState_updatesMaxTabIdAcrossWindows() {
        // Window 1 holds the highest saved tab ID, and this store loads window 0.
        TabStateDirectory.setBaseStateDirectoryForTests(mTemporaryFolder.getRoot());
        TabStateDirectory.resetTabbedModeStateDirectoryForTesting();
        TabIdManager.resetInstanceForTesting();
        writeTabbedMetadataFile(0, new int[] {1}, new int[] {2});
        writeTabbedMetadataFile(1, new int[] {5}, new int[] {10});

        mPersistentStore = createTabbedModeStore(mTabModelSelector, 0);
        RobolectricUtil.runAllBackgroundAndUi();
        mPersistentStore.loadState(false, false);

        // The next generated tab ID is above the highest ID across both windows.
        assertEquals(11, TabIdManager.getInstance().generateValidId(Tab.INVALID_TAB_ID));
    }

    @Test
    @Feature("TabPersistentStore")
    public void testLoadState_loadsOnlyOwnWindowWhenNotMerging() {
        // Two windows hold distinct tab counts on disk, with startup merge disabled.
        TabStateDirectory.setBaseStateDirectoryForTests(mTemporaryFolder.getRoot());
        TabStateDirectory.resetTabbedModeStateDirectoryForTesting();
        writeTabbedMetadataFile(0, new int[] {1, 2, 3}, new int[] {4, 5, 6});
        writeTabbedMetadataFile(1, new int[] {7, 8}, new int[] {9});

        when(mOtherTabModelSelector.getModel(false)).thenReturn(mOtherNormalTabModel);
        when(mOtherTabModelSelector.getModel(true)).thenReturn(mOtherIncognitoTabModel);
        mPersistentStore = createTabbedModeStore(mTabModelSelector, 0);
        TabPersistentStoreImpl otherStore = createTabbedModeStore(mOtherTabModelSelector, 1);
        RobolectricUtil.runAllBackgroundAndUi();

        mPersistentStore.loadState(false, false);
        otherStore.loadState(false, false);

        // Each store queues only the tabs from its own window.
        assertEquals(6, mPersistentStore.getRestoredTabCount());
        assertEquals(3, otherStore.getRestoredTabCount());
    }

    private void writeTabbedMetadataFile(
            int selectorIndex, @TabId int[] normalIds, @TabId int[] incognitoIds) {
        TabModelMetadata normal = new TabModelMetadata(0);
        for (int id : normalIds) {
            normal.ids.add(id);
            normal.urls.add(REGULAR_TAB_STRING_1 + id);
        }
        TabModelMetadata incognito = new TabModelMetadata(0);
        for (int id : incognitoIds) {
            incognito.ids.add(id);
            incognito.urls.add(INCOGNITO_TAB_STRING_1 + id);
        }
        File dir = TabStateDirectory.getOrCreateTabbedModeStateDirectory();
        File file =
                new File(
                        dir,
                        TabbedModeTabPersistencePolicy.getMetadataFileNameForIndex(selectorIndex));
        assertTrue(
                TabMetadataFileManager.saveListToFile(
                        file, new TabModelSelectorMetadata(normal, incognito)));
    }

    private TabPersistentStoreImpl createTabbedModeStore(
            TabModelSelector selector, int selectorIndex) {
        TabbedModeTabPersistencePolicy policy =
                new TabbedModeTabPersistencePolicy(
                        ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                        selectorIndex,
                        false,
                        true,
                        ObservableSuppliers.createNonNull(false));
        return new TabPersistentStoreImpl(
                TabOrchestratorType.TABBED,
                policy,
                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
                selector,
                mTabCreatorManager,
                mTabWindowManager,
                mSessionStateCryptor,
                true,
                true);
    }
}
