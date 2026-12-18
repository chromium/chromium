// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.AdditionalMatchers.aryEq;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;

import androidx.annotation.IntDef;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.Token;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridge;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridgeJni;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabDelegateFactory;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImplTest.TestTabModelObserver.ActiveStateChangeEvent;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.ClosedTab;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabCreatorManager;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Objects;

/** Unit tests for {@link TabModelSelectorImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabModelSelectorImplTest {
    // Test activity type that does not restore tab on cold restart.
    // Any type other than ActivityType.TABBED works.
    private static final @ActivityType int NO_RESTORE_TYPE = ActivityType.CUSTOM_TAB;
    private static final @TabRestoreEntryId int ENTRY_ID = 42;
    private static final int SOURCE_WINDOW_ID = 1;
    private static final int DEST_WINDOW_ID = 2;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier =
            new OneshotSupplierImpl<>();

    @Mock private TabContentManager mMockTabContentManager;
    @Mock private TabDelegateFactory mTabDelegateFactory;
    @Mock private NextTabPolicySupplier mNextTabPolicySupplier;
    @Mock private ModalDialogManager mModalDialogManager;

    @Mock
    private IncognitoTabModelObserver.IncognitoReauthDialogDelegate
            mIncognitoReauthDialogDelegateMock;

    @Mock private Callback<TabModel> mTabModelSupplierObserverMock;
    @Mock private Callback<Tab> mTabSupplierObserverMock;
    @Mock private Callback<Integer> mTabCountSupplierObserverMock;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Profile mOtherProfile;
    @Mock private Context mContext;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private RecentlyClosedBridge mRecentlyClosedBridge;
    @Mock private RecentlyClosedBridge.Natives mRecentlyClosedBridgeJni;

    @Mock
    private JniUniquePtr<RecentlyClosedBridge.NativeRecentlyClosedTabsBridge>
            mNativeRecentlyClosedBridge;

    @Mock private TabWindowManager mTabWindowManager;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private TabModelSelector mDestSelector;

    private Activity mSourceActivity;
    private Activity mDestActivity;
    private TabModelSelectorImpl mTabModelSelector;
    private MockTabCreatorManager mTabCreatorManager;
    private MockTabModel mRegularTabModel;
    private MockTabModel mIncognitoTabModel;
    private AsyncTabParamsManager mAsyncTabParamsManager;

    @Before
    public void setUp() {
        mSourceActivity = Robolectric.buildActivity(Activity.class).get();
        mDestActivity = Robolectric.buildActivity(Activity.class).get();
        doReturn(true).when(mIncognitoProfile).isOffTheRecord();
        doReturn(true).when(mIncognitoProfile).isIncognitoBranded();
        mTabCreatorManager = new MockTabCreatorManager();

        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);

        mAsyncTabParamsManager = AsyncTabParamsManagerFactory.createAsyncTabParamsManager();
        mProfileProviderSupplier.set(mProfileProvider);
        mTabModelSelector =
                new TabModelSelectorImpl(
                        mContext,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mAsyncTabParamsManager,
                        /* supportUndo= */ false,
                        NO_RESTORE_TYPE,
                        /* customTabProfileType= */ null,
                        TabModelType.STANDARD,
                        /* startIncognito= */ false,
                        SupportedProfileType.MIXED);

        TabRemover regularTabRemover =
                new PassthroughTabRemover(() -> mTabModelSelector.getModel(false));
        mRegularTabModel = spy(new MockTabModel(mProfile, null));
        mRegularTabModel.setActive(true);
        mRegularTabModel.setTabRemoverForTesting(regularTabRemover);
        TabRemover incognitoTabRemover =
                new PassthroughTabRemover(() -> mTabModelSelector.getModel(true));
        mIncognitoTabModel = new MockTabModel(mIncognitoProfile, null);
        mIncognitoTabModel.setTabRemoverForTesting(incognitoTabRemover);

        assertTrue(currentTabModelSupplierHasObservers());
        assertNull(mTabModelSelector.getCurrentTabModelSupplier().get());

        mTabCreatorManager.initialize(mTabModelSelector);
        mTabModelSelector.onNativeLibraryReadyInternal(
                mMockTabContentManager, mRegularTabModel, mIncognitoTabModel);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(
                mTabModelSelector.getModel(/* incognito= */ false),
                mTabModelSelector.getCurrentTabModelSupplier().get());
        assertEquals(
                mTabModelSelector.getCurrentModel(),
                mTabModelSelector.getCurrentTabModelSupplier().get());
    }

    @After
    public void tearDown() {
        mTabModelSelector.destroy();
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(currentTabModelSupplierHasObservers());
    }

    @Test
    public void testCurrentTabSupplier() {
        mTabModelSelector
                .getCurrentTabSupplier()
                .addSyncObserverAndPostIfNonNull(mTabSupplierObserverMock);
        assertNull(mTabModelSelector.getCurrentTabSupplier().get());

        MockTab normalTab = new MockTab(1, mProfile);
        mTabModelSelector
                .getModel(false)
                .addTab(
                        normalTab,
                        0,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND);
        mTabModelSelector.getModel(false).setIndex(0, TabSelectionType.FROM_USER);
        assertEquals(normalTab, mTabModelSelector.getModel(false).getCurrentTabSupplier().get());
        assertEquals(normalTab, mTabModelSelector.getCurrentTabSupplier().get());
        assertEquals(mTabModelSelector.getModel(false), mTabModelSelector.getCurrentModel());
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabSupplierObserverMock).onResult(eq(normalTab));

        MockTab incognitoTab = new MockTab(2, mIncognitoProfile);
        mTabModelSelector
                .getModel(true)
                .addTab(
                        incognitoTab,
                        0,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND);
        mTabModelSelector.getModel(true).setIndex(0, TabSelectionType.FROM_USER);
        assertEquals(normalTab, mTabModelSelector.getCurrentTabSupplier().get());
        assertEquals(mTabModelSelector.getModel(false), mTabModelSelector.getCurrentModel());

        mTabModelSelector.selectModel(true);
        assertEquals(incognitoTab, mTabModelSelector.getCurrentTabSupplier().get());
        assertEquals(mTabModelSelector.getModel(true), mTabModelSelector.getCurrentModel());
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabSupplierObserverMock).onResult(eq(incognitoTab));

        mTabModelSelector.selectModel(false);
        assertEquals(normalTab, mTabModelSelector.getCurrentTabSupplier().get());
        assertEquals(mTabModelSelector.getModel(false), mTabModelSelector.getCurrentModel());
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabSupplierObserverMock, times(2)).onResult(eq(normalTab));

        mTabModelSelector.getCurrentTabSupplier().removeObserver(mTabSupplierObserverMock);
    }

    @Test
    public void testCurrentModelTabCountSupplier() {
        mTabModelSelector
                .getCurrentModelTabCountSupplier()
                .addSyncObserverAndPostIfNonNull(mTabCountSupplierObserverMock);
        assertEquals(0, mTabModelSelector.getCurrentModelTabCountSupplier().get().intValue());
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabCountSupplierObserverMock).onResult(0);

        MockTab normalTab1 = new MockTab(1, mProfile);
        mTabModelSelector
                .getModel(false)
                .addTab(
                        normalTab1,
                        0,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabCountSupplierObserverMock).onResult(1);
        assertEquals(1, mTabModelSelector.getCurrentModelTabCountSupplier().get().intValue());

        MockTab normalTab2 = new MockTab(2, mProfile);
        mTabModelSelector
                .getModel(false)
                .addTab(
                        normalTab2,
                        0,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabCountSupplierObserverMock).onResult(2);
        assertEquals(2, mTabModelSelector.getCurrentModelTabCountSupplier().get().intValue());

        MockTab incognitoTab = new MockTab(2, mIncognitoProfile);
        mTabModelSelector
                .getModel(true)
                .addTab(
                        incognitoTab,
                        0,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabCountSupplierObserverMock).onResult(2);
        assertEquals(2, mTabModelSelector.getCurrentModelTabCountSupplier().get().intValue());

        mTabModelSelector.selectModel(true);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mTabCountSupplierObserverMock, times(2)).onResult(1);
        assertEquals(1, mTabModelSelector.getCurrentModelTabCountSupplier().get().intValue());

        ((MockTabModel) mTabModelSelector.getModel(false)).removeTab(normalTab1);
        ((MockTabModel) mTabModelSelector.getModel(false)).removeTab(normalTab2);
        assertEquals(1, mTabModelSelector.getCurrentModelTabCountSupplier().get().intValue());
        verify(mTabCountSupplierObserverMock, times(2)).onResult(1);

        mTabModelSelector.selectModel(false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(0, mTabModelSelector.getCurrentModelTabCountSupplier().get().intValue());
        verify(mTabCountSupplierObserverMock, times(2)).onResult(0);

        mTabModelSelector
                .getCurrentModelTabCountSupplier()
                .removeObserver(mTabCountSupplierObserverMock);
    }

    @Test
    public void testTabActivityAttachmentChanged_detaching() {
        MockTab tab = new MockTab(1, mProfile);
        mTabModelSelector
                .getModel(false)
                .addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        tab.updateAttachment(null, null);

        assertEquals(
                "detaching a tab should result in it being removed from the model",
                0,
                mTabModelSelector.getModel(false).getCount());
    }

    @Test
    public void testTabActivityAttachmentChanged_movingWindows() {
        MockTab tab = new MockTab(1, mProfile);
        mTabModelSelector
                .getModel(false)
                .addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        WindowAndroid window = mock(WindowAndroid.class);
        WeakReference<Context> weakContext = new WeakReference<>(mContext);
        when(window.getContext()).thenReturn(weakContext);
        doReturn(ObservableSuppliers.alwaysFalse()).when(window).getOcclusionSupplier();
        tab.updateAttachment(window, mTabDelegateFactory);

        assertEquals(
                "moving a tab between windows shouldn't remove it from the model",
                1,
                mTabModelSelector.getModel(false).getCount());
    }

    @Test
    public void testTabActivityAttachmentChanged_detachingWhileReparentingInProgress() {
        MockTab tab = new MockTab(1, mProfile);
        mTabModelSelector
                .getModel(false)
                .addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        mAsyncTabParamsManager.add(
                tab.getId(),
                new TabReparentingParams(
                        tab,
                        mTabModelSelector,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        AsyncTabParams.NO_RECREATION_TOKEN));

        mTabModelSelector.enterReparentingMode();
        tab.updateAttachment(null, null);

        assertEquals(
                "tab shouldn't be removed while reparenting is in progress",
                1,
                mTabModelSelector.getModel(false).getCount());
    }

    @Test
    public void
            testTabActivityAttachmentChanged_detachingWhileReparentingInProgress_untrackedTabRemoved() {
        MockTab tab = new MockTab(1, mProfile);
        mTabModelSelector
                .getModel(false)
                .addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        mAsyncTabParamsManager.add(
                tab.getId(),
                new TabReparentingParams(
                        tab,
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        AsyncTabParams.NO_RECREATION_TOKEN));

        mTabModelSelector.enterReparentingMode();
        tab.updateAttachment(null, null);

        assertEquals(
                "tab not parked for this selector should be removed on detach",
                0,
                mTabModelSelector.getModel(false).getCount());
    }

    @Test
    public void testTabActivityAttachmentChanged_detachingMovedTabsAfterDetachForReparenting() {
        TabRemover tabRemover =
                spy(new PassthroughTabRemover(() -> mTabModelSelector.getModel(false)));
        mRegularTabModel.setTabRemoverForTesting(tabRemover);
        MockTab tab = new MockTab(1, mProfile);
        mRegularTabModel.addTab(
                tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        mTabModelSelector.enterReparentingMode();
        mTabModelSelector.detachTabForReparenting(tab);
        tab.updateAttachment(null, null);

        assertEquals(0, mRegularTabModel.getCount());
        verify(tabRemover, never()).removeTab(any(), anyBoolean());
    }

    @Test
    public void
            testTabActivityAttachmentChanged_removingActiveTabWhileReparentingDoesNotShowParkedSibling() {
        MockTab parkedSibling = spy(new MockTab(1, mProfile));
        doReturn(true).when(parkedSibling).isDetachedFromActivity();
        MockTab activeTab = new MockTab(2, mProfile);

        // Mimic TabCollectionTabModelImpl#removeTabsAndSelectNext selecting the remaining sibling
        // and calling requestToShowTab(..., FROM_CLOSE) when the active tab is removed.
        mRegularTabModel.setTabRemoverForTesting(
                new PassthroughTabRemover(() -> mRegularTabModel) {
                    @Override
                    public void removeTab(
                            Tab tab, boolean allowDialog, TabModelActionListener listener) {
                        super.removeTab(tab, allowDialog, listener);
                        if (mRegularTabModel.getCount() > 0) {
                            mRegularTabModel.setIndex(0, TabSelectionType.FROM_CLOSE);
                            mTabModelSelector.requestToShowTab(
                                    mRegularTabModel.getTabAt(0), TabSelectionType.FROM_CLOSE);
                        }
                    }
                });

        mRegularTabModel.addTab(
                parkedSibling,
                0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_BACKGROUND);
        mRegularTabModel.addTab(
                activeTab, 1, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        mRegularTabModel.setIndex(1, TabSelectionType.FROM_USER);
        mTabModelSelector.requestToShowTab(activeTab, TabSelectionType.FROM_USER);

        mAsyncTabParamsManager.add(
                parkedSibling.getId(),
                new TabReparentingParams(
                        parkedSibling,
                        mTabModelSelector,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        AsyncTabParams.NO_RECREATION_TOKEN));

        mTabModelSelector.enterReparentingMode();
        activeTab.updateAttachment(null, null);

        assertEquals(1, mRegularTabModel.getCount());
        assertNull(mRegularTabModel.getTabById(activeTab.getId()));
        assertEquals(parkedSibling, mRegularTabModel.getTabAt(0));
        verify(parkedSibling, never()).show(anyInt());
    }

    /**
     * A test method to verify that {@link
     * IncognitoReauthDialogDelegate#OnBeforeIncognitoTabModelSelected} gets called before any other
     * {@link TabModelSelectorObserver} listening to {@link
     * TabModelSelectorObserver#getCurrentTabModelSupplier}.
     */
    @Test
    public void
            testIncognitoReauthDialogDelegate_OnBeforeIncognitoTabModelSelected_called_Before() {
        doNothing().when(mIncognitoReauthDialogDelegateMock).onBeforeIncognitoTabModelSelected();
        doNothing().when(mTabModelSupplierObserverMock).onResult(any());
        mTabModelSelector.setIncognitoReauthDialogDelegate(mIncognitoReauthDialogDelegateMock);
        mTabModelSelector
                .getCurrentTabModelSupplier()
                .addSyncObserverAndCallIfNonNull(mTabModelSupplierObserverMock);

        InOrder order = inOrder(mIncognitoReauthDialogDelegateMock, mTabModelSupplierObserverMock);
        mTabModelSelector.selectModel(/* incognito= */ true);

        order.verify(mIncognitoReauthDialogDelegateMock).onBeforeIncognitoTabModelSelected();
        order.verify(mTabModelSupplierObserverMock).onResult(any());

        mTabModelSelector
                .getCurrentTabModelSupplier()
                .removeObserver(mTabModelSupplierObserverMock);
    }

    /**
     * A test method to verify that {@link
     * IncognitoReauthDialogDelegate#onAfterRegularTabModelChanged} gets called.
     */
    @Test
    public void testIncognitoReauthDialogDelegate_onAfterRegularTabModelChanged() {
        // Start-off with an Incognito tab model. This is needed to set up the environment.
        mTabModelSelector.selectModel(/* incognito= */ true);

        mTabModelSelector.setIncognitoReauthDialogDelegate(mIncognitoReauthDialogDelegateMock);
        doNothing().when(mTabModelSupplierObserverMock).onResult(any());
        doNothing().when(mIncognitoReauthDialogDelegateMock).onAfterRegularTabModelChanged();

        InOrder order = inOrder(mTabModelSupplierObserverMock, mIncognitoReauthDialogDelegateMock);
        mTabModelSelector
                .getCurrentTabModelSupplier()
                .addSyncObserverAndCallIfNonNull(mTabModelSupplierObserverMock);
        order.verify(mTabModelSupplierObserverMock).onResult(any());

        mTabModelSelector.selectModel(/* incognito= */ false);
        RobolectricUtil.runAllBackgroundAndUi();

        order.verify(mTabModelSupplierObserverMock).onResult(any());
        order.verify(mIncognitoReauthDialogDelegateMock).onAfterRegularTabModelChanged();

        mTabModelSelector
                .getCurrentTabModelSupplier()
                .removeObserver(mTabModelSupplierObserverMock);
    }

    @Test
    public void testRequestToShowTab_IncognitoReauthPending_DoesNotShowTab() {
        mTabModelSelector.setIncognitoReauthDialogDelegate(mIncognitoReauthDialogDelegateMock);
        doReturn(true).when(mIncognitoReauthDialogDelegateMock).isIncognitoReauthPending();

        MockTab incognitoTab = spy(new MockTab(2, mIncognitoProfile));
        doReturn(true).when(incognitoTab).isHidden();

        mTabModelSelector.requestToShowTab(incognitoTab, TabSelectionType.FROM_USER);
        verify(incognitoTab, never()).show(anyInt());

        doReturn(false).when(mIncognitoReauthDialogDelegateMock).isIncognitoReauthPending();
        mTabModelSelector.requestToShowTab(incognitoTab, TabSelectionType.FROM_USER);
        verify(incognitoTab).show(TabSelectionType.FROM_USER);
    }

    @Test
    public void testOnActivityAttachmentChanged() {
        MockTabCreatorManager tabCreatorManager = new MockTabCreatorManager();
        TabModelSelectorImpl tabModelSelector =
                new TabModelSelectorImpl(
                        mContext,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        tabCreatorManager,
                        mNextTabPolicySupplier,
                        mAsyncTabParamsManager,
                        /* supportUndo= */ false,
                        NO_RESTORE_TYPE,
                        /* customTabProfileType= */ null,
                        TabModelType.STANDARD,
                        /* startIncognito= */ false,
                        SupportedProfileType.MIXED);
        MockTabModel regularTabModel = spy(new MockTabModel(mProfile, null));
        TabRemover regularTabRemover = new PassthroughTabRemover(() -> regularTabModel);
        regularTabModel.setActive(true);
        regularTabModel.setTabRemoverForTesting(regularTabRemover);
        TabUngrouper tabUngrouper = mock(TabUngrouper.class);
        when(regularTabModel.getTabUngrouper()).thenReturn(tabUngrouper);
        doAnswer(
                        invocation -> {
                            List<Tab> tabs = invocation.getArgument(0);
                            for (Tab tab : tabs) {
                                tab.setTabGroupId(null);
                                when(regularTabModel.isTabInTabGroup(tab)).thenReturn(false);
                            }
                            return null;
                        })
                .when(tabUngrouper)
                .ungroupTabs(any(), anyBoolean(), anyBoolean());
        tabCreatorManager.initialize(tabModelSelector);
        tabModelSelector.onNativeLibraryReadyInternal(
                mMockTabContentManager, regularTabModel, mIncognitoTabModel);
        MockTab tab0 = regularTabModel.addTab(0);
        MockTab tab1 = regularTabModel.addTab(1);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(0, regularTabModel.indexOf(tab0));
        assertEquals(1, regularTabModel.indexOf(tab1));

        for (TabObserver observer : tab1.getObservers()) {
            observer.onActivityAttachmentChanged(tab1, /* window= */ null);
        }
        verify(tabUngrouper, never()).ungroupTabs(any(), anyBoolean(), anyBoolean());
        assertEquals(0, regularTabModel.indexOf(tab0));
        assertEquals(TabModel.INVALID_TAB_INDEX, regularTabModel.indexOf(tab1));

        // Simulate the tab being ungrouped.
        tab0.setTabGroupId(TabGroupId.generateNew());
        when(regularTabModel.isTabInTabGroup(tab0)).thenReturn(true);

        for (TabObserver observer : tab0.getObservers()) {
            observer.onActivityAttachmentChanged(tab0, /* window= */ null);
        }
        verify(tabUngrouper).ungroupTabs(any(), anyBoolean(), anyBoolean());
        assertNull(tab0.getTabGroupId());
        assertEquals(TabModel.INVALID_TAB_INDEX, regularTabModel.indexOf(tab0));
    }

    @Test
    public void testInitDoesNotBroadcastInHeadless() {
        mTabModelSelector.destroy();

        TabModelJniBridge regularModel = mock(TabModelJniBridge.class);
        mTabModelSelector =
                new TabModelSelectorImpl(
                        mContext,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mAsyncTabParamsManager,
                        /* supportUndo= */ false,
                        NO_RESTORE_TYPE,
                        /* customTabProfileType= */ null,
                        TabModelType.STANDARD,
                        /* startIncognito= */ false,
                        SupportedProfileType.MIXED);
        when(regularModel.isActiveModel()).thenReturn(true);
        mTabModelSelector.initializeForTesting(regularModel, mIncognitoTabModel);
        mTabModelSelector.markTabStateInitialized();
        verify(regularModel, never()).broadcastSessionRestoreComplete();
    }

    @Test
    public void testTabObserverRemoved() {
        MockTab normalTab = new MockTab(1, mProfile);
        mTabModelSelector
                .getModel(false)
                .addTab(
                        normalTab,
                        0,
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND);
        int observerCount = normalTab.getObservers().size();
        mTabModelSelector.destroy();
        assertEquals(observerCount - 1, normalTab.getObservers().size());
    }

    @Test
    public void testOnActiveStateChangeCallbacks() {
        // Arrange:
        TabModel standardModel = mTabModelSelector.getModel(/* incognito= */ false);
        TabModel incognitoModel = mTabModelSelector.getModel(/* incognito= */ true);
        var standardModelObserver = new TestTabModelObserver(mTabModelSelector);
        var incognitoModelObserver = new TestTabModelObserver(mTabModelSelector);
        standardModel.addObserver(standardModelObserver);
        incognitoModel.addObserver(incognitoModelObserver);
        assertEquals(standardModel, mTabModelSelector.getCurrentModel());

        // Act:
        mTabModelSelector.selectModel(/* incognito= */ true);

        // Assert:
        List<ActiveStateChangeEvent> standardModelEvents =
                standardModelObserver.mActiveStateChangeEvents;
        List<ActiveStateChangeEvent> incognitoModelEvents =
                incognitoModelObserver.mActiveStateChangeEvents;
        assertEquals(2, standardModelEvents.size());
        assertEquals(
                new ActiveStateChangeEvent(
                        ActiveStateChangeEvent.Type.WILL_ACTIVE_STATE_CHANGE,
                        /* observedTabModel= */ standardModel,
                        /* currentTabModel= */ standardModel,
                        /* observedModelActive= */ false),
                standardModelEvents.get(0));
        assertEquals(
                new ActiveStateChangeEvent(
                        ActiveStateChangeEvent.Type.DID_ACTIVE_STATE_CHANGE,
                        /* observedTabModel= */ standardModel,
                        /* currentTabModel= */ incognitoModel,
                        /* observedModelActive= */ false),
                standardModelEvents.get(1));

        assertEquals(2, incognitoModelEvents.size());
        assertEquals(
                new ActiveStateChangeEvent(
                        ActiveStateChangeEvent.Type.WILL_ACTIVE_STATE_CHANGE,
                        /* observedTabModel= */ incognitoModel,
                        /* currentTabModel= */ standardModel,
                        /* observedModelActive= */ true),
                incognitoModelEvents.get(0));
        assertEquals(
                new ActiveStateChangeEvent(
                        ActiveStateChangeEvent.Type.DID_ACTIVE_STATE_CHANGE,
                        /* observedTabModel= */ incognitoModel,
                        /* currentTabModel= */ incognitoModel,
                        /* observedModelActive= */ true),
                incognitoModelEvents.get(1));

        // Cleanup:
        standardModel.removeObserver(standardModelObserver);
        incognitoModel.removeObserver(incognitoModelObserver);
    }

    private boolean currentTabModelSupplierHasObservers() {
        return mTabModelSelector.getCurrentTabModelSupplier().hasObservers();
    }

    /** {@link TabModelObserver} that tracks tab model events for testing. */
    static final class TestTabModelObserver implements TabModelObserver {

        /**
         * Represents one event received by either {@link #onWillActiveStateChange} or {@link
         * #onDidActiveStateChange}.
         */
        static final class ActiveStateChangeEvent {
            @IntDef({Type.WILL_ACTIVE_STATE_CHANGE, Type.DID_ACTIVE_STATE_CHANGE})
            @interface Type {
                int WILL_ACTIVE_STATE_CHANGE = 0;
                int DID_ACTIVE_STATE_CHANGE = 1;
            }

            final @Type int mType;
            final TabModel mObservedTabModel;
            final TabModel mCurrentTabModel;
            final boolean mObservedModelActive;

            ActiveStateChangeEvent(
                    @Type int type,
                    TabModel observedTabModel,
                    TabModel currentTabModel,
                    boolean observedModelActive) {
                mType = type;
                mObservedTabModel = observedTabModel;
                mCurrentTabModel = currentTabModel;
                mObservedModelActive = observedModelActive;
            }

            @Override
            public boolean equals(Object o) {
                if (this == o) return true;
                if (!(o instanceof ActiveStateChangeEvent that)) return false;
                return mType == that.mType
                        && Objects.equals(mObservedTabModel, that.mObservedTabModel)
                        && Objects.equals(mCurrentTabModel, that.mCurrentTabModel)
                        && mObservedModelActive == that.mObservedModelActive;
            }

            @Override
            public int hashCode() {
                return Objects.hash(
                        mType, mObservedTabModel, mCurrentTabModel, mObservedModelActive);
            }
        }

        final TabModelSelector mTabModelSelector;
        final List<ActiveStateChangeEvent> mActiveStateChangeEvents = new ArrayList<>();

        TestTabModelObserver(TabModelSelector tabModelSelector) {
            mTabModelSelector = tabModelSelector;
        }

        @Override
        public void onWillActiveStateChange(TabModel tabModel, boolean active) {
            mActiveStateChangeEvents.add(
                    new ActiveStateChangeEvent(
                            ActiveStateChangeEvent.Type.WILL_ACTIVE_STATE_CHANGE,
                            /* observedTabModel= */ tabModel,
                            mTabModelSelector.getCurrentModel(),
                            active));
        }

        @Override
        public void onDidActiveStateChange(TabModel tabModel, boolean active) {
            mActiveStateChangeEvents.add(
                    new ActiveStateChangeEvent(
                            ActiveStateChangeEvent.Type.DID_ACTIVE_STATE_CHANGE,
                            /* observedTabModel= */ tabModel,
                            mTabModelSelector.getCurrentModel(),
                            active));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testOnNewTabCreated_skipsInvalidateIfChangedForFrozenTabWhenEnabled() {
        MockTab tab = new MockTab(1, mProfile);
        tab.setIsInitialized(true);
        tab.setUrl(new GURL("https://example.com"));
        tab.setTabLaunchType(TabLaunchType.FROM_RESTORE);

        mRegularTabModel.addTab(
                tab, 0, TabLaunchType.FROM_RESTORE, TabCreationState.FROZEN_ON_RESTORE);
        verify(mMockTabContentManager, never()).invalidateIfChanged(anyInt(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testOnNewTabCreated_callsInvalidateIfChangedForActiveTabWhenEnabled() {
        MockTab tab = new MockTab(1, mProfile);
        tab.setIsInitialized(true);
        tab.setUrl(new GURL("https://example.com"));
        tab.setWebContentsOverrideForTesting(mock(WebContents.class));

        mRegularTabModel.addTab(
                tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        verify(mMockTabContentManager)
                .invalidateIfChanged(eq(1), eq(new GURL("https://example.com")));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testRestoreFrozenTab_withOptimizationsDisabled() {
        MockTab tab = new MockTab(1, mProfile);
        tab.setIsInitialized(true);
        tab.setUrl(new GURL("https://example.com"));
        tab.setTabLaunchType(TabLaunchType.FROM_RESTORE);

        mRegularTabModel.addTab(
                tab, 0, TabLaunchType.FROM_RESTORE, TabCreationState.FROZEN_ON_RESTORE);
        verify(mMockTabContentManager)
                .invalidateIfChanged(eq(1), eq(new GURL("https://example.com")));
    }

    @Test
    public void testMarkTabStateInitialized_WithStubRegularModel() {
        mTabModelSelector.destroy();
        mTabModelSelector =
                new TabModelSelectorImpl(
                        mContext,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        mTabCreatorManager,
                        mNextTabPolicySupplier,
                        mAsyncTabParamsManager,
                        /* supportUndo= */ false,
                        ActivityType.TABBED,
                        /* customTabProfileType= */ null,
                        TabModelType.STANDARD,
                        /* startIncognito= */ true,
                        SupportedProfileType.OFF_THE_RECORD);
        StubTabModel stubRegularModel = new StubTabModel(/* isIncognito= */ false, mProfile);
        mTabModelSelector.initializeForTesting(stubRegularModel, mIncognitoTabModel);
        mTabModelSelector.markTabStateInitialized();
        assertTrue(mTabModelSelector.isTabStateInitialized());
    }

    @Test
    public void testRestoreForUndo_passesPlacementArraysToBridge() {
        mTabModelSelector.setRecentlyClosedBridgeForTesting(mRecentlyClosedBridge);
        List<ClosedTab> tabs = createClosedTabs();
        when(mRecentlyClosedBridge.restoreForUndo(
                        eq(mRegularTabModel),
                        eq(ENTRY_ID),
                        aryEq(new int[] {5, 6}),
                        aryEq(new int[] {0, 3}),
                        aryEq(new boolean[] {true, false})))
                .thenReturn(new int[] {11, Tab.INVALID_TAB_ID});

        int[] restoredIds = mTabModelSelector.restoreForUndo(mRegularTabModel, ENTRY_ID, tabs);

        assertArrayEquals(new int[] {11, Tab.INVALID_TAB_ID}, restoredIds);
        verify(mRecentlyClosedBridge)
                .restoreForUndo(
                        eq(mRegularTabModel),
                        eq(ENTRY_ID),
                        aryEq(new int[] {5, 6}),
                        aryEq(new int[] {0, 3}),
                        aryEq(new boolean[] {true, false}));
    }

    @Test
    public void testRestoreForUndo_emptyBridgeResultReturnsInvalidIds() {
        mTabModelSelector.setRecentlyClosedBridgeForTesting(mRecentlyClosedBridge);
        when(mRecentlyClosedBridge.restoreForUndo(
                        eq(mRegularTabModel), eq(ENTRY_ID), any(), any(), any()))
                .thenReturn(new int[0]);

        int[] restoredIds =
                mTabModelSelector.restoreForUndo(mRegularTabModel, ENTRY_ID, createClosedTabs());

        assertArrayEquals(new int[] {Tab.INVALID_TAB_ID, Tab.INVALID_TAB_ID}, restoredIds);
    }

    @Test
    public void testRestoreForUndo_incognitoModelAsserts() {
        mTabModelSelector.setRecentlyClosedBridgeForTesting(mRecentlyClosedBridge);
        List<ClosedTab> tabs = createClosedTabs();

        assertThrows(
                AssertionError.class,
                () -> mTabModelSelector.restoreForUndo(mIncognitoTabModel, ENTRY_ID, tabs));
        verify(mRecentlyClosedBridge, never()).restoreForUndo(any(), anyInt(), any(), any(), any());
    }

    @Test
    public void testRecentlyClosedBridge_destroyedOnProfileDestroyed() {
        RecentlyClosedBridgeJni.setInstanceForTesting(mRecentlyClosedBridgeJni);
        when(mRecentlyClosedBridgeJni.init(any(), eq(mProfile)))
                .thenReturn(mNativeRecentlyClosedBridge);

        mTabModelSelector.initRecentlyClosedBridge(mProfile);
        assertNotNull(mTabModelSelector.mRecentlyClosedBridge);

        // Unrelated profile destruction must leave the bridge intact.
        ProfileManager.onProfileDestroyed(mOtherProfile);
        verify(mNativeRecentlyClosedBridge, never()).destroy();
        assertNotNull(mTabModelSelector.mRecentlyClosedBridge);
        assertEquals(TabModel.INVALID_TIMESTAMP, mTabModelSelector.getMostRecentClosureTime());
        verify(mRecentlyClosedBridgeJni, times(1)).getRecentlyClosedEntries(any(), any(), eq(1));

        // Destroying the bridge's profile tears down the bridge and guards subsequent calls.
        ProfileManager.onProfileDestroyed(mProfile);
        verify(mNativeRecentlyClosedBridge).destroy();
        assertNull(mTabModelSelector.mRecentlyClosedBridge);

        mTabModelSelector.openMostRecentlyClosedEntry(mRegularTabModel);
        assertEquals(TabModel.INVALID_TIMESTAMP, mTabModelSelector.getMostRecentClosureTime());
        assertArrayEquals(
                new int[] {Tab.INVALID_TAB_ID, Tab.INVALID_TAB_ID},
                mTabModelSelector.restoreForUndo(mRegularTabModel, ENTRY_ID, createClosedTabs()));
        verify(mRecentlyClosedBridgeJni, never()).openMostRecentlyClosedEntry(any(), any());
        verify(mRecentlyClosedBridgeJni, times(1)).getRecentlyClosedEntries(any(), any(), eq(1));
        verify(mRecentlyClosedBridgeJni, never())
                .restoreForUndo(any(), any(), anyInt(), any(), any(), any());

        // Subsequent selector destroy() must remain safe and idempotent.
        mTabModelSelector.destroy();
    }

    @Test
    public void testRecentlyClosedBridge_skippedWhenProfileShutdownStarted() {
        RecentlyClosedBridgeJni.setInstanceForTesting(mRecentlyClosedBridgeJni);
        when(mProfile.shutdownStarted()).thenReturn(true);

        mTabModelSelector.initRecentlyClosedBridge(mProfile);
        assertNull(mTabModelSelector.mRecentlyClosedBridge);
        verify(mRecentlyClosedBridgeJni, never()).init(any(), any());

        mTabModelSelector.openMostRecentlyClosedEntry(mRegularTabModel);
        assertEquals(TabModel.INVALID_TIMESTAMP, mTabModelSelector.getMostRecentClosureTime());
        assertArrayEquals(
                new int[] {Tab.INVALID_TAB_ID, Tab.INVALID_TAB_ID},
                mTabModelSelector.restoreForUndo(mRegularTabModel, ENTRY_ID, createClosedTabs()));
    }

    @Test
    public void testRequestToShowTab_defersThumbnailCaptureOnlyForForegroundSwitch() {
        Tab tab1 = createAttachedTab();
        Tab tab2 = createAttachedTab();
        Tab tab3 = createAttachedTab();

        // Show tab1 initially.
        mTabModelSelector.requestToShowTab(tab1, TabSelectionType.FROM_USER);

        InOrder inOrder = inOrder(mMockTabContentManager, tab1);

        // Switch from tab1 to tab2 in foreground (FROM_USER): defers thumbnail capture.
        mTabModelSelector.requestToShowTab(tab2, TabSelectionType.FROM_USER);
        inOrder.verify(mMockTabContentManager)
                .cacheTabThumbnail(tab1, /* deferUntilNextFrame= */ true);
        inOrder.verify(tab1).hide(TabHidingType.CHANGED_TABS);

        // Switch away from tab2 on exit (FROM_EXIT): does NOT defer thumbnail capture.
        mTabModelSelector.requestToShowTab(tab3, TabSelectionType.FROM_EXIT);
        verify(mMockTabContentManager).cacheTabThumbnail(tab2, /* deferUntilNextFrame= */ false);

        // Switch away from tab3 to null: does NOT defer thumbnail capture.
        mTabModelSelector.requestToShowTab(/* tab= */ null, TabSelectionType.FROM_USER);
        verify(mMockTabContentManager).cacheTabThumbnail(tab3, /* deferUntilNextFrame= */ false);
    }

    @Test
    public void testRequestToShowTab_skipsThumbnailCaptureForAlreadyHiddenTab() {
        Tab tab1 = createAttachedTab();
        Tab tab2 = createAttachedTab();

        mTabModelSelector.requestToShowTab(tab1, TabSelectionType.FROM_USER);
        when(tab1.isHidden()).thenReturn(true);

        mTabModelSelector.requestToShowTab(tab2, TabSelectionType.FROM_USER);
        verify(mMockTabContentManager, never()).cacheTabThumbnail(eq(tab1), anyBoolean());
    }

    @Test
    public void testRequestToShowTab_skipsDetachedSplitViewPartner() {
        Tab attachedTab = createAttachedTab();
        Tab detachedPartnerTab = mock(Tab.class);
        when(detachedPartnerTab.isDetachedFromActivity()).thenReturn(true);

        SplitTabId splitTabId = SplitTabId.fromRawToken(new Token(1L, 2L));
        when(attachedTab.getSplitTabId()).thenReturn(splitTabId);
        SplitTabData splitTabData =
                new SplitTabData(
                        splitTabId,
                        List.of(attachedTab, detachedPartnerTab),
                        new SplitTabVisualData(
                                SplitTabLayout.SIDE_BY_SIDE,
                                SplitTabVisualData.DEFAULT_SPLIT_RATIO));
        doReturn(splitTabData).when(mRegularTabModel).getSplitTabData(splitTabId);

        mTabModelSelector.requestToShowTab(attachedTab, TabSelectionType.FROM_USER);

        verify(attachedTab).show(TabSelectionType.FROM_USER);
        verify(detachedPartnerTab, never()).show(anyInt());
    }

    @Test
    public void testMoveTabToWindow_matchingProfile() {
        MockTab regularTab = new MockTab(1, mProfile);
        mRegularTabModel.addTab(
                regularTab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        setUpCrossWindowMove(/* isOffTheRecord= */ false, mProfile, mock(TabModel.class));

        assertTrue(mTabModelSelector.moveTabToWindow(regularTab, mDestActivity, /* newIndex= */ 0));

        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        DEST_WINDOW_ID,
                        Collections.singletonList(regularTab),
                        /* destTabIndex= */ 0,
                        Tab.INVALID_TAB_ID,
                        /* bringToFront= */ false);

        // Destination mixed window with an empty (0-tab) IncognitoTabModel should still accept
        // an OTR tab of the same profile.
        MockTab incognitoTab = new MockTab(2, mIncognitoProfile);
        mIncognitoTabModel.addTab(
                incognitoTab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        setUpCrossWindowMove(
                /* isOffTheRecord= */ true, mIncognitoProfile, mock(IncognitoTabModel.class));

        assertTrue(
                mTabModelSelector.moveTabToWindow(incognitoTab, mDestActivity, /* newIndex= */ 0));

        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        DEST_WINDOW_ID,
                        Collections.singletonList(incognitoTab),
                        /* destTabIndex= */ 0,
                        Tab.INVALID_TAB_ID,
                        /* bringToFront= */ false);
    }

    @Test
    public void testMoveTabToWindow_rejected() {
        MockTab tab = new MockTab(1, mProfile);
        mRegularTabModel.addTab(
                tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);

        // Missing destination selector.
        when(mTabWindowManager.getIdForWindow(mDestActivity))
                .thenReturn(TabWindowManager.INVALID_WINDOW_ID);
        assertFalse(mTabModelSelector.moveTabToWindow(tab, mDestActivity, /* newIndex= */ 0));

        // Cross-profile destination.
        setUpCrossWindowMove(
                /* isOffTheRecord= */ false, mock(Profile.class), mock(TabModel.class));
        assertFalse(mTabModelSelector.moveTabToWindow(tab, mDestActivity, /* newIndex= */ 0));

        // StubTabModel (extends EmptyTabModel) destination, even with matching profile.
        setUpCrossWindowMove(
                /* isOffTheRecord= */ false,
                mProfile,
                new StubTabModel(/* isIncognito= */ false, mProfile));
        assertFalse(mTabModelSelector.moveTabToWindow(tab, mDestActivity, /* newIndex= */ 0));

        // Source profile shutting down, even when destination selector would otherwise match.
        setUpCrossWindowMove(/* isOffTheRecord= */ false, mProfile, mock(TabModel.class));
        when(mProfile.shutdownStarted()).thenReturn(true);
        assertFalse(mTabModelSelector.moveTabToWindow(tab, mDestActivity, /* newIndex= */ 0));

        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());
    }

    @Test
    public void testMoveTabToWindow_supportedProfileType_withoutStubTabModel() {
        MockTab regularTab = new MockTab(1, mProfile);
        mRegularTabModel.addTab(
                regularTab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        MockTab incognitoTab = new MockTab(2, mIncognitoProfile);
        mIncognitoTabModel.addTab(
                incognitoTab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        when(mTabWindowManager.getIdForWindow(mDestActivity)).thenReturn(DEST_WINDOW_ID);

        // Non-stub mock models simulate sEnforceIncognitoIsolation being disabled.
        // REGULAR window rejects OTR tab even without StubTabModel.
        TabModelSelectorImpl regularOnlySelector =
                createDestSelector(SupportedProfileType.REGULAR, /* startIncognito= */ false);
        when(mTabWindowManager.getTabModelSelectorById(DEST_WINDOW_ID))
                .thenReturn(regularOnlySelector);
        assertFalse(
                mTabModelSelector.moveTabToWindow(incognitoTab, mDestActivity, /* newIndex= */ 0));
        regularOnlySelector.destroy();

        // OFF_THE_RECORD window rejects regular tab even without StubTabModel.
        TabModelSelectorImpl otrOnlySelector =
                createDestSelector(SupportedProfileType.OFF_THE_RECORD, /* startIncognito= */ true);
        when(mTabWindowManager.getTabModelSelectorById(DEST_WINDOW_ID)).thenReturn(otrOnlySelector);
        assertFalse(
                mTabModelSelector.moveTabToWindow(regularTab, mDestActivity, /* newIndex= */ 0));
        otrOnlySelector.destroy();

        verify(mMultiInstanceOrchestrator, never())
                .moveTabsToWindowByIdChecked(anyInt(), any(), anyInt(), anyInt(), anyBoolean());

        // MIXED window allows matching profile move.
        TabModelSelectorImpl mixedSelector =
                createDestSelector(SupportedProfileType.MIXED, /* startIncognito= */ false);
        when(mTabWindowManager.getTabModelSelectorById(DEST_WINDOW_ID)).thenReturn(mixedSelector);
        assertTrue(mTabModelSelector.moveTabToWindow(regularTab, mDestActivity, /* newIndex= */ 0));
        verify(mMultiInstanceOrchestrator)
                .moveTabsToWindowByIdChecked(
                        DEST_WINDOW_ID,
                        Collections.singletonList(regularTab),
                        /* destTabIndex= */ 0,
                        Tab.INVALID_TAB_ID,
                        /* bringToFront= */ false);
        mixedSelector.destroy();
    }

    @Test
    public void testMoveTabGroupToWindow_matchingProfile() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        Tab groupedTab = mock(Tab.class);
        when(groupedTab.getId()).thenReturn(1);
        when(groupedTab.getTabGroupId()).thenReturn(tabGroupId);
        when(groupedTab.getUrl()).thenReturn(new GURL("https://example.com"));
        when(groupedTab.getContext()).thenReturn(mSourceActivity);
        mRegularTabModel.addTab(
                groupedTab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        mRegularTabModel.setIndex(0, TabSelectionType.FROM_USER);
        doReturn(true).when(mRegularTabModel).containsTabGroup(tabGroupId);
        doReturn(List.of(groupedTab)).when(mRegularTabModel).getTabsInGroup(tabGroupId);
        setUpCrossWindowMove(/* isOffTheRecord= */ false, mProfile, mock(TabModel.class));
        when(mTabWindowManager.getIdForWindow(mSourceActivity)).thenReturn(SOURCE_WINDOW_ID);

        boolean moved =
                mTabModelSelector.moveTabGroupToWindow(
                        tabGroupId, mDestActivity, /* newIndex= */ 0, /* isIncognito= */ false);

        assertTrue(moved);
        verify(mMultiInstanceOrchestrator)
                .moveTabGroupToWindowByIdChecked(eq(DEST_WINDOW_ID), any(), eq(0), eq(false));
    }

    @Test
    public void testMoveTabGroupToWindow_rejected() {
        TabGroupId tabGroupId = TabGroupId.generateNew();
        doReturn(true).when(mRegularTabModel).containsTabGroup(tabGroupId);

        // Cross-profile destination.
        setUpCrossWindowMove(
                /* isOffTheRecord= */ false, mock(Profile.class), mock(TabModel.class));
        assertFalse(
                mTabModelSelector.moveTabGroupToWindow(
                        tabGroupId, mDestActivity, /* newIndex= */ 0, /* isIncognito= */ false));

        // Null source profile must not match via Objects.equals(null, null) and must short-circuit
        // before looking up the destination selector.
        clearInvocations(mTabWindowManager);
        doReturn(null).when(mRegularTabModel).getProfile();
        when(mDestSelector.getProfile(false)).thenReturn(null);
        assertFalse(
                mTabModelSelector.moveTabGroupToWindow(
                        tabGroupId, mDestActivity, /* newIndex= */ 0, /* isIncognito= */ false));
        verify(mTabWindowManager, never()).getTabModelSelectorById(anyInt());

        verify(mMultiInstanceOrchestrator, never())
                .moveTabGroupToWindowByIdChecked(anyInt(), any(), anyInt(), anyBoolean());
    }

    private TabModelSelectorImpl createDestSelector(
            @SupportedProfileType int supportedProfileType, boolean startIncognito) {
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        when(mProfileProvider.getOffTheRecordProfile()).thenReturn(mIncognitoProfile);
        TabModelSelectorImpl selector =
                new TabModelSelectorImpl(
                        mContext,
                        mModalDialogManager,
                        mProfileProviderSupplier,
                        new MockTabCreatorManager(),
                        mNextTabPolicySupplier,
                        mAsyncTabParamsManager,
                        /* supportUndo= */ false,
                        NO_RESTORE_TYPE,
                        /* customTabProfileType= */ null,
                        TabModelType.STANDARD,
                        startIncognito,
                        supportedProfileType);
        TabModelInternal normalModel = mock(TabModelInternal.class);
        IncognitoTabModelInternal incognitoModel = mock(IncognitoTabModelInternal.class);
        when(incognitoModel.isIncognito()).thenReturn(true);
        selector.initializeForTesting(normalModel, incognitoModel);
        return selector;
    }

    private void setUpCrossWindowMove(
            boolean isOffTheRecord, Profile destProfile, TabModel destModel) {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        when(mTabWindowManager.getIdForWindow(mDestActivity)).thenReturn(DEST_WINDOW_ID);
        when(mTabWindowManager.getTabModelSelectorById(DEST_WINDOW_ID)).thenReturn(mDestSelector);
        when(mDestSelector.getModel(isOffTheRecord)).thenReturn(destModel);
        when(mDestSelector.getProfile(isOffTheRecord)).thenReturn(destProfile);
    }

    private static Tab createAttachedTab() {
        Tab tab = mock(Tab.class);
        when(tab.isInitialized()).thenReturn(true);
        WebContents webContents = mock(WebContents.class);
        WindowAndroid windowAndroid = mock(WindowAndroid.class);
        when(webContents.getTopLevelNativeWindow()).thenReturn(windowAndroid);
        when(tab.getWebContents()).thenReturn(webContents);
        return tab;
    }

    private static List<ClosedTab> createClosedTabs() {
        return List.of(
                new ClosedTab(
                        /* id= */ 5,
                        /* title= */ "Tab 5",
                        /* groupId= */ null,
                        /* indexInGroup= */ TabList.INVALID_TAB_INDEX,
                        /* modelIndex= */ 0,
                        /* pinned= */ true,
                        /* wasSelected= */ false),
                new ClosedTab(
                        /* id= */ 6,
                        /* title= */ "Tab 6",
                        /* groupId= */ null,
                        /* indexInGroup= */ TabList.INVALID_TAB_INDEX,
                        /* modelIndex= */ 3,
                        /* pinned= */ false,
                        /* wasSelected= */ true));
    }
}
