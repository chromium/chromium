// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.CallbackUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.media.MediaCaptureDevicesDispatcherAndroid;
import org.chromium.chrome.browser.media.MediaCaptureDevicesDispatcherAndroidJni;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridge;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBridgeJni;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.NextTabPolicy.NextTabPolicySupplier;
import org.chromium.chrome.browser.tabmodel.undo.UndoBarCallbackHost;
import org.chromium.chrome.browser.tabmodel.undo.UndoBarCallbackHost.UndoBarCallback;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureCallback;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.ClosedTab;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot.GroupData;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridgeJni;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.components.visited_url_ranking.url_grouping.TabSelectionCause;
import org.chromium.content_public.browser.AdditionalNavigationParams;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ResourceRequestBody;
import org.chromium.ui.mojom.WindowOpenDisposition;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Unit tests for {@link TabCollectionTabModelImpl}. More substantive tests are in {@link
 * TabCollectionTabModelImplTest}.
 */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS)
public class TabCollectionTabModelImplUnitTest {
    private static final long TAB_MODEL_JNI_BRIDGE_PTR = 875943L;
    private static final long TAB_COLLECTION_TAB_MODEL_IMPL_PTR = 378492L;
    private static final @TabRestoreEntryId int ENTRY_ID = 42;
    private static final TabGroupId HIDDEN_GROUP_ID = TabGroupId.generateNew();
    private static final TabGroupId REOPENED_GROUP_ID = TabGroupId.generateNew();
    private static final String HIDDEN_GROUP_SYNC_ID = "sync-hidden-1";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModelJniBridge.Natives mTabModelJniBridgeJni;
    @Mock private TabCollectionTabModelImpl.Natives mTabCollectionTabModelImplJni;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJni;
    @Mock private MediaCaptureDevicesDispatcherAndroid.Natives mMediaCaptureJni;
    @Mock private RecentlyClosedBridge.Natives mRecentlyClosedBridgeJni;
    @Mock private Profile mProfile;
    @Mock private Profile mOtrProfile;
    @Mock private TabCreator mRegularTabCreator;
    @Mock private TabCreator mIncognitoTabCreator;
    @Mock private TabModelOrderController mOrderController;
    @Mock private TabContentManager mTabContentManager;
    @Mock private TabModelDelegate mTabModelDelegate;
    @Mock private NextTabPolicySupplier mNextTabPolicySupplier;
    @Mock private AsyncTabParamsManager mAsyncTabParamsManager;
    @Mock private TabRemover mTabRemover;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private ScopedStorageBatch mScopedStorageBatch;
    @Mock private TabModelObserver mTabModelObserver;
    @Mock private TabModelObserver mTrailingTabModelObserver;
    @Mock private PendingTabClosureManager mPendingTabClosureManager;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private TabModel mIncognitoTabModel;

    private TabCollectionTabModelImpl mTabModel;
    private List<Tab> mTabs;
    private boolean mExpectNoJniCalls;
    private int mBatchGetCount;

    @Before
    public void setUp() {
        // Required to use MockTab.
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(false);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        // Pending closures pause media, which queries media capture state.
        MediaCaptureDevicesDispatcherAndroidJni.setInstanceForTesting(mMediaCaptureJni);

        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mProfile.isIncognitoBranded()).thenReturn(false);
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);
        when(mOtrProfile.isIncognitoBranded()).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn("Default");
        when(mOtrProfile.getOriginalProfile()).thenReturn(mProfile);

        TabModelJniBridgeJni.setInstanceForTesting(mTabModelJniBridgeJni);
        when(mTabModelJniBridgeJni.init(
                        any(TabModelJniBridge.class),
                        eq(mProfile),
                        eq(ActivityType.TABBED),
                        eq(null),
                        eq(TabModelType.STANDARD)))
                .thenAnswer(inv -> JniUniquePtr.createForTesting(TAB_MODEL_JNI_BRIDGE_PTR));

        TabCollectionTabModelImplJni.setInstanceForTesting(mTabCollectionTabModelImplJni);
        when(mTabCollectionTabModelImplJni.init(any()))
                .thenAnswer(
                        inv -> JniUniquePtr.createForTesting(TAB_COLLECTION_TAB_MODEL_IMPL_PTR));

        mTabs = new ArrayList<>();
        mExpectNoJniCalls = false;

        when(mTabCollectionTabModelImplJni.getAllTabs(any()))
                .thenAnswer(
                        invocation -> {
                            if (mExpectNoJniCalls) {
                                org.junit.Assert.fail("JNI getAllTabs called when not expected");
                            }
                            return new ArrayList<>(mTabs);
                        });

        when(mTabCollectionTabModelImplJni.addTabRecursive(
                        any(), any(Tab.class), anyInt(), any(), anyBoolean(), anyBoolean()))
                .thenAnswer(
                        invocation -> {
                            Tab tab = invocation.getArgument(1);
                            int index = invocation.getArgument(2);
                            mTabs.add(index, tab);
                            return index;
                        });

        doAnswer(
                        invocation -> {
                            Tab tab = invocation.getArgument(1);
                            mTabs.remove(tab);
                            return null;
                        })
                .when(mTabCollectionTabModelImplJni)
                .removeTab(any(), any(Tab.class));

        when(mTabCollectionTabModelImplJni.moveTabRecursive(
                        any(), anyInt(), anyInt(), any(), anyBoolean()))
                .thenAnswer(
                        invocation -> {
                            int oldIndex = invocation.getArgument(1);
                            int newIndex = invocation.getArgument(2);
                            TabGroupId newGroupId = invocation.getArgument(3);
                            Tab tab = mTabs.get(oldIndex);
                            mTabs.remove(oldIndex);
                            tab.setTabGroupId(newGroupId);
                            mTabs.add(newIndex, tab);
                            return newIndex;
                        });

        when(mTabCollectionTabModelImplJni.getTabsInGroup(any(), any()))
                .thenAnswer(
                        invocation -> {
                            TabGroupId groupId = invocation.getArgument(1);
                            if (groupId == null) return Collections.emptyList();
                            List<Tab> result = new ArrayList<>();
                            for (Tab t : mTabs) {
                                if (groupId.equals(t.getTabGroupId())) {
                                    result.add(t);
                                }
                            }
                            return result;
                        });

        when(mTabCollectionTabModelImplJni.getTabCountForGroup(any(), any()))
                .thenAnswer(
                        invocation -> {
                            TabGroupId groupId = invocation.getArgument(1);
                            if (groupId == null) return 0;
                            int count = 0;
                            for (Tab t : mTabs) {
                                if (groupId.equals(t.getTabGroupId())) {
                                    count++;
                                }
                            }
                            return count;
                        });

        when(mTabCollectionTabModelImplJni.moveTabGroupTo(any(), any(), anyInt()))
                .thenAnswer(
                        invocation -> {
                            TabGroupId groupId = invocation.getArgument(1);
                            int newIndex = invocation.getArgument(2);
                            List<Tab> groupTabs = new ArrayList<>();
                            for (Tab t : mTabs) {
                                if (groupId.equals(t.getTabGroupId())) {
                                    groupTabs.add(t);
                                }
                            }
                            mTabs.removeAll(groupTabs);
                            mTabs.addAll(newIndex, groupTabs);
                            return newIndex;
                        });

        mTabModel = createStandardModel(mProfile, /* supportUndo= */ false);
        mTabModel.addObserver(mTabModelObserver);

        when(mTabModelDelegate.getCurrentModel()).thenReturn(mTabModel);
    }

    @After
    public void tearDown() {
        MediaCaptureDevicesDispatcherAndroidJni.setInstanceForTesting(null);
        mTabModel.destroy();
    }

    @Test
    public void testGetTabRemover() {
        assertEquals(mTabRemover, mTabModel.getTabRemover());
    }

    @Test
    public void testGetTabCreator() {
        assertEquals(mRegularTabCreator, mTabModel.getTabCreator());
    }

    @Test
    public void testOpenNewTabDestroysAdditionalNavigationParamsWhenDiscarded() {
        MockTab parent = createMockTab(/* tabId= */ 1, mProfile);
        ResourceRequestBody.setNativesForTesting(mock(ResourceRequestBody.Natives.class));
        ResourceRequestBody postData = ResourceRequestBody.createFromBytes(new byte[0]);

        // 1. Parent is closing: params are destroyed and no tab is created.
        parent.setClosing(true);
        AdditionalNavigationParams closingParams = mock(AdditionalNavigationParams.class);
        mTabModel.openNewTab(
                parent,
                GURL.emptyGURL(),
                /* initiatorOrigin= */ null,
                /* extraHeaders= */ "",
                postData,
                WindowOpenDisposition.NEW_FOREGROUND_TAB,
                /* persistParentage= */ false,
                /* isRendererInitiated= */ false,
                /* hasUserGesture= */ false,
                closingParams);
        verify(closingParams).destroy();
        verify(mRegularTabCreator, never()).createNewTab(any(), anyInt(), any());

        // 2. Crossing into incognito from a non-incognito parent: params are destroyed and not
        // forwarded on LoadUrlParams.
        parent.setClosing(false);
        AdditionalNavigationParams otrParams = mock(AdditionalNavigationParams.class);
        mTabModel.openNewTab(
                parent,
                GURL.emptyGURL(),
                /* initiatorOrigin= */ null,
                /* extraHeaders= */ "",
                postData,
                WindowOpenDisposition.OFF_THE_RECORD,
                /* persistParentage= */ false,
                /* isRendererInitiated= */ false,
                /* hasUserGesture= */ false,
                otrParams);
        verify(otrParams).destroy();
        ArgumentCaptor<LoadUrlParams> loadUrlParamsCaptor =
                ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mIncognitoTabCreator)
                .createNewTab(
                        loadUrlParamsCaptor.capture(),
                        eq(TabLaunchType.FROM_LONGPRESS_FOREGROUND),
                        isNull());
        assertNull(loadUrlParamsCaptor.getValue().getAdditionalNavigationParams());
    }

    @Test
    public void testBroadcastSessionRestoreComplete() {
        mTabModel.completeInitialization();

        verify(mTabModelObserver).restoreCompleted();
        assertTrue(mTabModel.isInitializationComplete());

        mTabModel.broadcastSessionRestoreComplete();

        verify(mTabModelJniBridgeJni).broadcastSessionRestoreComplete(any());
    }

    @Test
    public void testCompleteInitializationTwice() {
        mTabModel.completeInitialization();
        assertThrows(AssertionError.class, mTabModel::completeInitialization);
    }

    @Test
    public void testIsTabStateInitialized() {
        when(mTabModelDelegate.isTabStateInitialized()).thenReturn(false);
        assertFalse(mTabModel.isTabStateInitialized());
        assertTrue(mTabModel.isSessionRestoreInProgress());

        when(mTabModelDelegate.isTabStateInitialized()).thenReturn(true);
        assertTrue(mTabModel.isTabStateInitialized());
        assertFalse(mTabModel.isSessionRestoreInProgress());
    }

    @Test
    public void testAddTabBasic() {
        @TabId int tabId = 789;
        MockTab tab = createMockTab(tabId, mProfile);
        tab.setIsInitialized(true);
        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);

        assertEquals(tab, mTabModel.getTabById(tabId));
        verifyBatchedAndReset();
    }

    @Test
    public void testAddTabDuplicate() {
        @TabId int tabId = 789;
        MockTab tab = createMockTab(tabId, mProfile);
        tab.setIsInitialized(true);
        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);
        verifyBatchedAndReset();

        assertThrows(
                AssertionError.class,
                () ->
                        mTabModel.addTab(
                                tab,
                                /* index= */ 1,
                                TabLaunchType.FROM_CHROME_UI,
                                TabCreationState.LIVE_IN_FOREGROUND));
        verify(mScopedStorageBatch, atLeastOnce()).close();
    }

    @Test
    public void testAddTabWrongModel() {
        @TabId int tabId = 789;
        MockTab otrTab = createMockTab(tabId, mOtrProfile);
        otrTab.setIsInitialized(true);
        assertThrows(
                IllegalStateException.class,
                () ->
                        mTabModel.addTab(
                                otrTab,
                                /* index= */ 1,
                                TabLaunchType.FROM_CHROME_UI,
                                TabCreationState.LIVE_IN_FOREGROUND));
        verifyBatchedAndReset();
    }

    @Test
    public void testAddTab_alreadyHasParentCollection() {
        when(mTabModelDelegate.getModel(true)).thenReturn(EmptyTabModel.getInstance(true));
        @TabId int tabId = 789;
        MockTab tab = spy(createMockTab(tabId, mProfile));
        tab.setIsInitialized(true);
        doReturn(true).when(tab).hasParentCollection();

        IllegalStateException exception =
                assertThrows(
                        IllegalStateException.class,
                        () ->
                                mTabModel.addTab(
                                        tab,
                                        /* index= */ 0,
                                        TabLaunchType.FROM_CHROME_UI,
                                        TabCreationState.LIVE_IN_FOREGROUND));

        String message = exception.getMessage();
        assertNotNull(message);
        assertTrue(message.contains("caller=addTab("));
        assertTrue(message.contains("hasAsyncTabParams=false"));
        verify(mTabCollectionTabModelImplJni, never())
                .addTabRecursive(any(), eq(tab), anyInt(), any(), anyBoolean(), anyBoolean());
        verifyBatchedAndReset();
    }

    @Test
    public void testAddTab_MigratesRootIdVisualDataAndResetsRootId() {
        @TabId int rootId = 456;
        @TabId int tabId = 789;
        TabGroupId tabGroupId = TabGroupId.generateNew();
        String groupTitle = "Restored Group";
        int groupColor = 1;
        Context context = ContextUtils.getApplicationContext();
        String rootIdKey = String.valueOf(rootId);

        context.getSharedPreferences(
                        TabGroupVisualDataStore.TAB_GROUP_TITLES_FILE_NAME, Context.MODE_PRIVATE)
                .edit()
                .putString(rootIdKey, groupTitle)
                .apply();
        context.getSharedPreferences(
                        TabGroupVisualDataStore.TAB_GROUP_COLORS_FILE_NAME, Context.MODE_PRIVATE)
                .edit()
                .putInt(rootIdKey, groupColor)
                .apply();

        MockTab tab = createMockTab(tabId, mProfile);
        tab.setRootId(rootId);
        tab.setTabGroupId(tabGroupId);
        tab.setIsInitialized(true);

        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.FROZEN_FOR_LAZY_LOAD);

        assertEquals(tabId, tab.getRootId());
        assertEquals(groupTitle, TabGroupVisualDataStore.getTabGroupTitle(mProfile, tabGroupId));
        assertEquals(groupColor, TabGroupVisualDataStore.getTabGroupColor(mProfile, tabGroupId));
        verify(mTabCollectionTabModelImplJni)
                .createTabGroup(
                        any(),
                        eq(tabGroupId),
                        eq(groupTitle),
                        eq(groupColor),
                        /* isCollapsed= */ eq(false));
        verifyBatchedAndReset();
    }

    @Test
    public void testGetCount() {
        mTabs.add(createMockTab(1, mProfile));
        mTabs.add(createMockTab(2, mProfile));
        mTabs.add(createMockTab(3, mProfile));
        mTabs.add(createMockTab(4, mProfile));
        mTabs.add(createMockTab(5, mProfile));
        assertEquals("Incorrect tab count", 5, mTabModel.getCount());
        verify(mTabCollectionTabModelImplJni).getAllTabs(any());
    }

    @Test
    public void testGetCount_nativeNotInitialized() {
        mTabModel.destroy();
        mExpectNoJniCalls = true;
        assertEquals(
                "Tab count should be 0 when native is not initialized", 0, mTabModel.getCount());
        verify(mTabModelObserver, atLeastOnce()).onDestroy();
    }

    @Test
    public void testIndexOf() {
        MockTab tab = createMockTab(123, mProfile);
        tab.setIsInitialized(true);
        mTabs.add(createMockTab(1, mProfile));
        mTabs.add(createMockTab(2, mProfile));
        mTabs.add(tab);
        assertEquals("Incorrect tab index", 2, mTabModel.indexOf(tab));
        verify(mTabCollectionTabModelImplJni).getAllTabs(any());
    }

    @Test
    public void testIndexOf_tabNotFound() {
        MockTab tab = createMockTab(123, mProfile);
        tab.setIsInitialized(true);
        assertEquals(
                "Incorrect tab index for non-existent tab",
                TabList.INVALID_TAB_INDEX,
                mTabModel.indexOf(tab));
    }

    @Test
    public void testIndexOf_nullTab() {
        assertEquals(
                "Index of null tab should be invalid",
                TabList.INVALID_TAB_INDEX,
                mTabModel.indexOf(null));
        verify(mTabCollectionTabModelImplJni, never()).getAllTabs(any());
    }

    @Test
    public void testIndexOf_nativeNotInitialized() {
        mTabModel.destroy(); // Destroys native ptr.
        mExpectNoJniCalls = true;
        assertEquals(
                "Index should be invalid when native is not initialized",
                TabList.INVALID_TAB_INDEX,
                mTabModel.indexOf(MockTab.createAndInitialize(123, mProfile)));
    }

    @Test
    public void testIsTabInTabGroup() {
        MockTab tab = createMockTab(123, mProfile);
        tab.setIsInitialized(true);
        assertFalse(mTabModel.isTabInTabGroup(tab));
        tab.setTabGroupId(TabGroupId.generateNew());
        assertTrue(mTabModel.isTabInTabGroup(tab));
    }

    @Test
    public void testGetRelatedTabList_Basic() {
        int tabId = 123;
        MockTab tab1 = createMockTab(tabId, mProfile);
        tab1.setIsInitialized(true);
        mTabModel.addTab(
                tab1,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);

        assertEquals(Collections.emptyList(), mTabModel.getRelatedTabList(43789));
        assertEquals(Collections.singletonList(tab1), mTabModel.getRelatedTabList(tabId));
    }

    @Test
    public void testGetTabsInGroup_Null() {
        assertEquals(Collections.emptyList(), mTabModel.getTabsInGroup(null));
    }

    @Test
    public void testGetTabsInGroup_NativeNotInitialized() {
        mTabModel.destroy();
        mExpectNoJniCalls = true;
        assertEquals(Collections.emptyList(), mTabModel.getTabsInGroup(TabGroupId.generateNew()));
    }

    @Test
    public void testMergeListOfTabsToExistingGroup() {
        TabGroupId groupId = TabGroupId.generateNew();
        MockTab tab0 = createMockTab(0, mProfile);
        MockTab tab1 = createMockTab(1, mProfile);
        MockTab tab2 = createMockTab(2, mProfile);
        MockTab tab3 = createMockTab(3, mProfile);
        MockTab tab4 = createMockTab(4, mProfile);
        MockTab tab5 = createMockTab(5, mProfile);
        tab2.setTabGroupId(groupId);
        tab3.setTabGroupId(groupId);
        mTabs.addAll(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

        when(mTabCollectionTabModelImplJni.tabGroupExists(any(), eq(groupId))).thenReturn(true);

        // Merging into a non-existent group should no-op.
        mTabModel.mergeListOfTabsToExistingGroup(
                List.of(tab1),
                TabGroupId.generateNew(),
                /* indexInGroup= */ null,
                TabGroupMergeNotificationType.DONT_NOTIFY);
        assertEquals(List.of(tab0, tab1, tab2, tab3, tab4, tab5), mTabs);

        // Append tab5 to the end of the existing group.
        mTabModel.mergeListOfTabsToExistingGroup(
                List.of(tab5),
                groupId,
                /* indexInGroup= */ null,
                TabGroupMergeNotificationType.DONT_NOTIFY);
        assertEquals(groupId, tab5.getTabGroupId());
        assertEquals(List.of(tab0, tab1, tab2, tab3, tab5, tab4), mTabs);

        // Insert tab1 at index 1 in the existing group.
        mTabModel.mergeListOfTabsToExistingGroup(
                List.of(tab1),
                groupId,
                /* indexInGroup= */ 1,
                TabGroupMergeNotificationType.DONT_NOTIFY);
        assertEquals(groupId, tab1.getTabGroupId());
        assertEquals(List.of(tab0, tab2, tab1, tab3, tab5, tab4), mTabs);
    }

    @Test
    public void testSetIndex() {
        // Simulate a regular Profile.
        doReturn(false).when(mProfile).isOffTheRecord();
        doReturn(false).when(mProfile).isIncognitoBranded();

        TabCollectionTabModelImpl model =
                getModel(mProfile, mTabModelDelegate, mScopedStorageBatch);

        model.setIndex(0, TabSelectionCause.FROM_USER);
        verify(mTabModelDelegate).selectModel(/* incognito= */ false);
        verifyBatchedAndReset();
        model.destroy();

        // Simulate an incognito Profile.
        doReturn(true).when(mProfile).isOffTheRecord();
        doReturn(true).when(mProfile).isIncognitoBranded();
        reset(mTabModelDelegate);

        TabCollectionTabModelImpl incognitoModel =
                getModel(mProfile, mTabModelDelegate, mScopedStorageBatch);

        incognitoModel.setIndex(0, TabSelectionCause.FROM_USER);
        verify(mTabModelDelegate).selectModel(/* incognito= */ true);
        verifyBatchedAndReset();
        incognitoModel.destroy();

        // Simulate an ephemeral profile.
        doReturn(true).when(mProfile).isOffTheRecord();
        doReturn(false).when(mProfile).isIncognitoBranded();
        reset(mTabModelDelegate);

        TabCollectionTabModelImpl ephemeralModel =
                getModel(mProfile, mTabModelDelegate, mScopedStorageBatch);

        ephemeralModel.setIndex(0, TabSelectionCause.FROM_USER);
        verify(mTabModelDelegate).selectModel(/* incognito= */ true);
        verifyBatchedAndReset();
        ephemeralModel.destroy();
    }

    @Test
    public void testSetIndex_recordsSelectedTabInTabGroupUserActions() {
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));
        addTabsAndResetObserver(/* count= */ 2);
        Tab tab2 = mTabModel.getTabById(2);
        tab2.setTabGroupId(TabGroupId.generateNew());
        mTabModel.setActive(true);

        UserActionTester tester = new UserActionTester();
        try {
            // Tab 1 is currently selected (not in a group). Switching to grouped tab 2 from user
            // records both .All and .User.
            mTabModel.setIndex(1, TabSelectionType.FROM_USER);
            assertEquals(1, tester.getActionCount("TabGroups.SelectedTabInTabGroup.All"));
            assertEquals(1, tester.getActionCount("TabGroups.SelectedTabInTabGroup.User"));
            assertEquals(0, tester.getActionCount("TabGroups.SelectedTabNotInTabGroup.All"));
            assertEquals(0, tester.getActionCount("TabGroups.SelectedTabNotInTabGroup.User"));

            // Re-selecting the already-selected grouped tab only records .All.
            mTabModel.setIndex(1, TabSelectionType.FROM_USER);
            assertEquals(2, tester.getActionCount("TabGroups.SelectedTabInTabGroup.All"));
            assertEquals(1, tester.getActionCount("TabGroups.SelectedTabInTabGroup.User"));

            // Non-user selection of ungrouped tab 1 only records .All.
            mTabModel.setIndex(0, TabSelectionType.FROM_CLOSE);
            assertEquals(1, tester.getActionCount("TabGroups.SelectedTabNotInTabGroup.All"));
            assertEquals(0, tester.getActionCount("TabGroups.SelectedTabNotInTabGroup.User"));

            // User switch back to grouped tab 2 records both .All and .User, and switching to
            // ungrouped tab 1 from user records both .All and .User.
            mTabModel.setIndex(1, TabSelectionType.FROM_USER);
            mTabModel.setIndex(0, TabSelectionType.FROM_USER);
            assertEquals(3, tester.getActionCount("TabGroups.SelectedTabInTabGroup.All"));
            assertEquals(2, tester.getActionCount("TabGroups.SelectedTabInTabGroup.User"));
            assertEquals(2, tester.getActionCount("TabGroups.SelectedTabNotInTabGroup.All"));
            assertEquals(1, tester.getActionCount("TabGroups.SelectedTabNotInTabGroup.User"));
        } finally {
            tester.tearDown();
        }
    }

    @Test
    public void testConstructor_isIncognito() {
        // Mock a profile that is incognito.
        doReturn(true).when(mOtrProfile).isOffTheRecord();
        doReturn(true).when(mOtrProfile).isIncognitoBranded();

        TabCollectionTabModelImpl incognitoModel =
                createStandardModel(mOtrProfile, /* supportUndo= */ true);

        assertFalse(incognitoModel.supportsPendingClosures());
        assertNull(incognitoModel.getUserDataHost());
        incognitoModel.destroy();
    }

    @Test
    public void testRemoveTabsAndSelectNext_closeLastIncognitoTabWithStubRegularModel() {
        doReturn(true).when(mOtrProfile).isOffTheRecord();
        doReturn(true).when(mOtrProfile).isIncognitoBranded();

        TabCollectionTabModelImpl incognitoModel =
                createStandardModel(mOtrProfile, /* supportUndo= */ false);

        MockTab tabToClose = createMockTab(123, mOtrProfile);
        tabToClose.setIsInitialized(true);
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any())).thenReturn(0);
        incognitoModel.addTab(
                tabToClose, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        verifyBatchedAndReset();

        StubTabModel stubRegularModel = new StubTabModel(/* isIncognito= */ false, mProfile);
        when(mTabModelDelegate.getModel(false)).thenReturn(stubRegularModel);
        when(mTabModelDelegate.getModel(true)).thenReturn(incognitoModel);

        incognitoModel.closeTabs(TabClosureParams.closeAllTabs().allowUndo(false).build());
        verify(mTabModelDelegate).getModel(true);
        incognitoModel.destroy();
    }

    @Test
    public void testAddTab_willOpenInForeground() {
        // Mock a profile that is incognito.
        doReturn(true).when(mOtrProfile).isOffTheRecord();
        doReturn(true).when(mOtrProfile).isIncognitoBranded();

        TabCollectionTabModelImpl incognitoModel =
                createStandardModel(mOtrProfile, /* supportUndo= */ false);

        MockTab tab = createMockTab(123, mOtrProfile);
        tab.setIsInitialized(true);
        incognitoModel.addTab(
                tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        verify(mOrderController).willOpenInForeground(TabLaunchType.FROM_CHROME_UI, true);
        verifyBatchedAndReset();
        incognitoModel.destroy();
    }

    @Test
    public void testRemoveTabsAndSelectNext_nextIsInOtherModel() {
        MockTab tabToClose = createMockTab(123, mProfile);
        tabToClose.setIsInitialized(true);
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any())).thenReturn(0);
        mTabModel.addTab(
                tabToClose, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        verifyBatchedAndReset();

        MockTab nextTab = createMockTab(456, mOtrProfile);
        nextTab.setIsInitialized(true);
        doReturn(true).when(mOtrProfile).isOffTheRecord();

        TabModel incognitoTabModel = mock();
        when(mTabModelDelegate.getModel(true)).thenReturn(incognitoTabModel);

        mTabModel.closeTabs(
                TabClosureParams.closeTab(tabToClose)
                        .allowUndo(false)
                        .recommendedNextTab(nextTab)
                        .build());
        verify(mTabModelDelegate).getModel(true);
        verifyBatchedAndReset();
    }

    @Test
    public void testGetTabCreator_isIncognito() {
        // Mock a profile that is incognito.
        doReturn(true).when(mOtrProfile).isOffTheRecord();
        doReturn(true).when(mOtrProfile).isIncognitoBranded();

        TabCollectionTabModelImpl incognitoModel =
                createStandardModel(mOtrProfile, /* supportUndo= */ false);

        assertEquals(mIncognitoTabCreator, incognitoModel.getTabCreator());
        incognitoModel.destroy();
    }

    @Test
    public void testOpenTabProgrammatically_nonIncognitoOtr() {
        doReturn(true).when(mOtrProfile).isOffTheRecord();
        doReturn(false).when(mOtrProfile).isIncognitoBranded();

        TabCollectionTabModelImpl otrModel =
                createStandardModel(mOtrProfile, /* supportUndo= */ false);

        otrModel.openTabProgrammatically(
                JUnitTestGURLs.EXAMPLE_URL, /* index= */ 0, TabLaunchType.FROM_TAB_LIST_INTERFACE);

        verify(mIncognitoTabCreator)
                .createNewTab(
                        any(LoadUrlParams.class),
                        eq(TabLaunchType.FROM_TAB_LIST_INTERFACE),
                        isNull(),
                        eq(0));
        verify(mRegularTabCreator, never())
                .createNewTab(any(LoadUrlParams.class), anyInt(), any(), anyInt());
        otrModel.destroy();
    }

    @Test
    public void testGetMostRecentClosureTime() {
        // With pending closures supported, should return pending closure manager's time.
        when(mPendingTabClosureManager.getMostRecentClosureTime()).thenReturn(10L);
        mTabModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);
        assertEquals(10L, mTabModel.getMostRecentClosureTime());

        // With pending closures supported but no time, should return model delegate's time.
        when(mPendingTabClosureManager.getMostRecentClosureTime()).thenReturn(0L);
        when(mTabModelDelegate.getMostRecentClosureTime()).thenReturn(5L);
        assertEquals(5L, mTabModel.getMostRecentClosureTime());

        // Without pending closures, should return model delegate's time.
        mTabModel.setPendingTabClosureManagerForTesting(null);
        assertEquals(5L, mTabModel.getMostRecentClosureTime());
    }

    @Test
    public void testAddTab_NotifyPendingTabClosureManager() {
        @TabId int tabId = 789;
        MockTab tab = createMockTab(tabId, mProfile);
        tab.setIsInitialized(true);
        when(mPendingTabClosureManager.getRewoundList()).thenReturn(mock(TabList.class));
        mTabModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);

        mTabModel.addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        verify(mPendingTabClosureManager).notifyTabAdded(eq(tab), eq(0));
        verify(mPendingTabClosureManager, never()).resetState();
        verifyBatchedAndReset();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_undoableClosureRework_finalizesInModelOrder() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        setMockPendingTabClosureManager(mTabModel);
        // The mocked order controller inserts at index 0, so the model order is tab3, tab2, tab1.
        MockTab tab1 = addTabAtFront(1);
        MockTab tab2 = addTabAtFront(2);
        MockTab tab3 = addTabAtFront(3);
        assertEquals(List.of(tab3, tab2, tab1), mTabs);

        mTabModel.closeTabs(
                TabClosureParams.closeTabs(List.of(tab1, tab3)).allowUndo(true).build());

        verify(mTabModelObserver)
                .onFinishingMultipleTabClosure(
                        eq(List.of(tab3, tab1)),
                        eq(true),
                        eq(TabClosingSource.UNKNOWN),
                        isNull(),
                        eq(false),
                        eq(true));
        verify(mPendingTabClosureManager, never()).addTabClosureEvent(any(), any(), anyInt());
        assertEquals(List.of(tab2), mTabs);
        assertTrue(tab1.isDestroyed());
        assertTrue(tab3.isDestroyed());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_noUndo_finalizesInRequestOrder() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        setMockPendingTabClosureManager(mTabModel);
        // The mocked order controller inserts at index 0, so the model order is tab3, tab2, tab1.
        MockTab tab1 = addTabAtFront(1);
        MockTab tab2 = addTabAtFront(2);
        MockTab tab3 = addTabAtFront(3);
        assertEquals(List.of(tab3, tab2, tab1), mTabs);

        mTabModel.closeTabs(
                TabClosureParams.closeTabs(List.of(tab1, tab3)).allowUndo(false).build());

        verify(mTabModelObserver)
                .onFinishingMultipleTabClosure(
                        eq(List.of(tab1, tab3)),
                        eq(true),
                        eq(TabClosingSource.UNKNOWN),
                        isNull(),
                        eq(false),
                        eq(false));
        verify(mPendingTabClosureManager, never()).addTabClosureEvent(any(), any(), anyInt());
        assertEquals(List.of(tab2), mTabs);
        assertTrue(tab1.isDestroyed());
        assertTrue(tab3.isDestroyed());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_undoableClosureReworkDisabled_pendsInRequestOrder() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        setMockPendingTabClosureManager(mTabModel);
        MockTab tab1 = addTabAtFront(1);
        addTabAtFront(2);
        MockTab tab3 = addTabAtFront(3);

        mTabModel.closeTabs(
                TabClosureParams.closeTabs(List.of(tab1, tab3)).allowUndo(true).build());

        verify(mPendingTabClosureManager)
                .addTabClosureEvent(
                        eq(List.of(tab1, tab3)), isNull(), eq(TabClosingSource.UNKNOWN));
        verify(mTabModelObserver, never())
                .onFinishingMultipleTabClosure(
                        any(), anyBoolean(), anyInt(), any(), anyBoolean(), anyBoolean());
        verify(mTabModelObserver, never()).onFinishingMultipleTabClosure(any(), anyBoolean());
        assertFalse(tab1.isDestroyed());
        assertFalse(tab3.isDestroyed());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCancelTabClosure_soundBlockedDoesNotUnmute() {
        WebsitePreferenceBridge.Natives websitePreferenceBridgeJni =
                mock(WebsitePreferenceBridge.Natives.class);
        WebsitePreferenceBridgeJni.setInstanceForTesting(websitePreferenceBridgeJni);

        TabCollectionTabModelImpl undoModel =
                createStandardModel(mProfile, /* supportUndo= */ true);
        when(mTabModelDelegate.getModel(false)).thenReturn(undoModel);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(undoModel);

        MockTab tab = createMockTab(1, mProfile);
        WebContents webContents = tab.getWebContents();
        when(webContents.getLastCommittedUrl()).thenReturn(JUnitTestGURLs.EXAMPLE_URL);
        when(websitePreferenceBridgeJni.getContentSetting(
                        mProfile,
                        ContentSettingsType.SOUND,
                        JUnitTestGURLs.EXAMPLE_URL,
                        JUnitTestGURLs.EXAMPLE_URL))
                .thenReturn(ContentSetting.BLOCK);

        undoModel.addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_BACKGROUND);
        undoModel.closeTabs(TabClosureParams.closeTab(tab).allowUndo(true).build());
        verify(webContents).setAudioMuted(true);
        assertNull(undoModel.getTabById(tab.getId()));

        undoModel.cancelTabClosure(tab.getId());

        assertEquals(tab, undoModel.getTabById(tab.getId()));
        verify(webContents, never()).setAudioMuted(false);
        undoModel.destroy();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCancelTabClosure_alreadyHasParentCollection() {
        TabCollectionTabModelImpl undoModel =
                createStandardModel(mProfile, /* supportUndo= */ true);
        when(mTabModelDelegate.getModel(false)).thenReturn(undoModel);
        when(mTabModelDelegate.getModel(true)).thenReturn(EmptyTabModel.getInstance(true));
        when(mTabModelDelegate.getCurrentModel()).thenReturn(undoModel);

        MockTab tab = spy(createMockTab(1, mProfile));
        int tabId = tab.getId();
        undoModel.addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_BACKGROUND);
        undoModel.closeTabs(TabClosureParams.closeTab(tab).allowUndo(true).build());
        assertNull(undoModel.getTabById(tabId));
        clearInvocations(mTabCollectionTabModelImplJni);

        doReturn(true).when(tab).hasParentCollection();
        IllegalStateException exception =
                assertThrows(
                        IllegalStateException.class, () -> undoModel.cancelTabClosure(tabId));

        String message = exception.getMessage();
        assertNotNull(message);
        assertTrue(message.contains("caller=insertUndoneTabClosureAt"));
        assertTrue(message.contains("hasAsyncTabParams=false"));
        verify(mTabCollectionTabModelImplJni, never())
                .addTabRecursive(any(), eq(tab), anyInt(), any(), anyBoolean(), anyBoolean());
        undoModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);
        undoModel.destroy();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_undoable_stopsMediaCapture() {
        TabCollectionTabModelImpl undoModel =
                createStandardModel(mProfile, /* supportUndo= */ true);
        when(mTabModelDelegate.getModel(false)).thenReturn(undoModel);
        when(mTabModelDelegate.getCurrentModel()).thenReturn(undoModel);

        MockTab nonCapturingTab = spy(createMockTab(1, mProfile));
        WebContents nonCapturingWebContents = nonCapturingTab.getWebContents();

        MockTab capturingTab = spy(createMockTab(2, mProfile));
        WebContents capturingWebContents = capturingTab.getWebContents();
        when(mMediaCaptureJni.isCapturingAudio(capturingWebContents)).thenReturn(true);

        undoModel.addTab(
                nonCapturingTab,
                0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_BACKGROUND);
        undoModel.addTab(
                capturingTab, 1, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_BACKGROUND);
        undoModel.closeTabs(
                TabClosureParams.closeTabs(List.of(nonCapturingTab, capturingTab))
                        .allowUndo(true)
                        .build());

        verify(mMediaCaptureJni, never()).notifyStopped(nonCapturingWebContents);
        verify(nonCapturingTab, never()).discard();
        verify(mMediaCaptureJni).notifyStopped(capturingWebContents);
        verify(capturingTab).discard();
        undoModel.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_undoableClosureRework_archivedModelFinalizesImmediately() {
        TabCollectionTabModelImpl archivedModel = createArchivedModel();
        when(mTabModelDelegate.getModel(false)).thenReturn(archivedModel);
        archivedModel.addObserver(mTabModelObserver);
        setMockPendingTabClosureManager(archivedModel);
        MockTab tab1 = createArchivedMockTab(1);
        MockTab tab2 = createArchivedMockTab(2);
        archivedModel.addTab(
                tab1, 0, TabLaunchType.FROM_RESTORE, TabCreationState.FROZEN_ON_RESTORE);
        archivedModel.addTab(
                tab2, 0, TabLaunchType.FROM_RESTORE, TabCreationState.FROZEN_ON_RESTORE);

        archivedModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(true).build());

        verify(mPendingTabClosureManager, never()).addTabClosureEvent(any(), any(), anyInt());
        verify(mTabModelObserver, never()).onTabClosePending(any(), anyBoolean(), anyInt());
        verify(mTabModelObserver)
                .onFinishingMultipleTabClosure(
                        eq(List.of(tab1)),
                        eq(true),
                        eq(TabClosingSource.UNKNOWN),
                        isNull(),
                        eq(false),
                        eq(true));
        verify(mTabModelObserver).tabClosureCommitted(tab1);
        assertTrue(tab1.isDestroyed());
        archivedModel.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCommitAllTabClosures_undoableClosureRework_nothingPendingNotifies() {
        mTabModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);

        mTabModel.commitAllTabClosures();

        verify(mPendingTabClosureManager, never()).commitAllTabClosures();
        verify(mTabModelObserver).allTabsClosureCommitted(/* isIncognito= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCommitAllTabClosures_undoableClosureRework_pendingCommitsAndNotifiesOnce() {
        mTabModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);
        when(mPendingTabClosureManager.hasPendingClosures()).thenReturn(true, false);

        mTabModel.commitAllTabClosures();

        verify(mPendingTabClosureManager).commitAllTabClosures();
        verify(mTabModelObserver).allTabsClosureCommitted(/* isIncognito= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCommitAllTabClosures_undoableClosureRework_noPendingSupportDoesNotNotify() {
        assertFalse(mTabModel.supportsPendingClosures());

        mTabModel.commitAllTabClosures();

        verify(mTabModelObserver, never()).allTabsClosureCommitted(anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCommitAllTabClosures_undoableClosureRework_archivedModelNotifiesWhenEmpty() {
        TabCollectionTabModelImpl archivedModel = createArchivedModel();
        archivedModel.addObserver(mTabModelObserver);
        archivedModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);

        archivedModel.commitAllTabClosures();

        verify(mPendingTabClosureManager, never()).commitAllTabClosures();
        verify(mTabModelObserver).allTabsClosureCommitted(/* isIncognito= */ false);
        archivedModel.destroy();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void
            testCommitAllTabClosures_undoableClosureReworkDisabled_nothingPendingDoesNotNotify() {
        mTabModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);

        mTabModel.commitAllTabClosures();

        verify(mPendingTabClosureManager, never()).commitAllTabClosures();
        verify(mTabModelObserver, never()).allTabsClosureCommitted(anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testInternalCommit_undoableClosureRework_nothingPendingDoesNotNotify() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        mTabModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);
        MockTab tab1 = createMockTab(/* tabId= */ 1, mProfile);
        MockTab tab2 = createMockTab(/* tabId= */ 2, mProfile);

        mTabModel.addTab(
                tab1,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_BACKGROUND);
        mTabModel.addTab(
                tab2,
                /* index= */ 1,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_BACKGROUND);
        mTabModel.moveTab(tab2.getId(), /* newIndex= */ 1);
        mTabModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(false).build());
        mTabModel.removeTab(tab2);
        mTabModel.destroy();

        verify(mPendingTabClosureManager, never()).commitAllTabClosures();
        verify(mTabModelObserver, never()).allTabsClosureCommitted(anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testInternalCommit_undoableClosureRework_pendingCommitsAndNotifiesOnce() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        mTabModel.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);
        when(mPendingTabClosureManager.hasPendingClosures()).thenReturn(true, false);
        MockTab tab = createMockTab(/* tabId= */ 1, mProfile);

        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_BACKGROUND);

        verify(mPendingTabClosureManager).commitAllTabClosures();
        verify(mTabModelObserver).allTabsClosureCommitted(/* isIncognito= */ false);

        reset(mPendingTabClosureManager, mTabModelObserver);
        when(mPendingTabClosureManager.hasPendingClosures()).thenReturn(true, false);

        mTabModel.closeTabs(TabClosureParams.closeTab(tab).allowUndo(false).build());

        verify(mPendingTabClosureManager).commitAllTabClosures();
        verify(mTabModelObserver).allTabsClosureCommitted(/* isIncognito= */ false);
    }

    @Test
    public void testIsClosingAllTabs() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);

        assertFalse(mTabModel.isClosingAllTabs());

        MockTab tab1 = createMockTab(1, mProfile);
        tab1.setIsInitialized(true);
        mTabModel.addTab(
                tab1, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        verifyBatchedAndReset();

        MockTab tab2 = createMockTab(2, mProfile);
        tab2.setIsInitialized(true);
        mTabModel.addTab(
                tab2, 1, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        verifyBatchedAndReset();

        assertFalse(mTabModel.isClosingAllTabs());

        mTabModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(false).build());

        assertFalse(mTabModel.isClosingAllTabs());

        mTabModel.closeTabs(TabClosureParams.closeTab(tab2).allowUndo(false).build());

        assertTrue(mTabModel.isClosingAllTabs());
    }

    @Test
    public void testDetachTabForReparenting_BeforeDestroyPreservesTab() {
        when(mTabModelDelegate.isReparentingInProgress()).thenReturn(true);

        long newCollectionPtr = TAB_COLLECTION_TAB_MODEL_IMPL_PTR + 1;
        JniUniquePtr<TabCollectionTabModelImpl.NativeTabCollectionTabModelImpl> newPtr =
                JniUniquePtr.createForTesting(newCollectionPtr);
        List<Tab> newTabs = new ArrayList<>();
        doReturn(newPtr).when(mTabCollectionTabModelImplJni).init(eq(mProfile));
        when(mTabCollectionTabModelImplJni.getAllTabs(eq(newPtr))).thenReturn(newTabs);
        when(mTabCollectionTabModelImplJni.addTabRecursive(
                        eq(newPtr), any(Tab.class), anyInt(), any(), anyBoolean(), anyBoolean()))
                .thenAnswer(
                        invocation -> {
                            Tab addedTab = invocation.getArgument(1);
                            int index = invocation.getArgument(2);
                            newTabs.add(index, addedTab);
                            return index;
                        });
        TabCollectionTabModelImpl newTabModel =
                getModel(mProfile, mTabModelDelegate, mScopedStorageBatch);

        MockTab tab = createMockTab(1, mProfile);
        mTabModel.addTab(tab, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        verifyBatchedAndReset();
        mTabModel.setTabsMultiSelected(Collections.singleton(1), /* isSelected= */ true);
        reset(mTabModelObserver);

        mTabModel.detachTabForReparenting(tab);

        assertEquals(0, mTabModel.getCount());
        assertNull(mTabModel.getTabById(1));
        assertNull(mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        verify(mTabCollectionTabModelImplJni).removeTab(any(), eq(tab));
        verify(mTabModelObserver, never()).tabRemoved(any());
        verify(mTabModelObserver, never()).willCloseTabs(any(), anyBoolean(), anyBoolean());
        verify(mTabModelObserver, never()).onTabsSelectionChanged();

        // Restore the tab into the recreated Activity's model, remove its AsyncTabParams, and run
        // OldActivity.onDestroy(). The tab in newTabModel must remain live (not destroyed).
        newTabModel.addTab(tab, 0, TabLaunchType.FROM_RESTORE, TabCreationState.FROZEN_ON_RESTORE);
        when(mAsyncTabParamsManager.hasParamsForTabId(1)).thenReturn(false);
        mTabModel.destroy();
        assertEquals(1, newTabModel.getCount());
        assertEquals(tab, newTabModel.getTabAt(0));
        assertFalse(newTabModel.getTabAt(0).isDestroyed());

        newTabModel.destroy();
    }

    @Test
    public void testDetachTabForReparenting_UpdatesPendingTabClosureManager() {
        // Arrange:
        TabCollectionTabModelImpl tabModel = createStandardModel(mProfile, /* supportUndo= */ true);
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));

        MockTab tab1 = createMockTab(1, mProfile);
        MockTab tab2 = createMockTab(2, mProfile);
        tabModel.addTab(tab1, 0, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);
        tabModel.addTab(tab2, 1, TabLaunchType.FROM_CHROME_UI, TabCreationState.LIVE_IN_FOREGROUND);

        // With undo enabled, getComprehensiveModel() returns PendingTabClosureManager's rewound
        // tab list, so asserting on it verifies that the manager stays in sync.
        TabList tabList = tabModel.getComprehensiveModel();
        assertEquals(2, tabModel.getCount());
        assertEquals(2, tabList.getCount());
        assertEquals(tab1, tabList.getTabAt(0));
        assertEquals(tab2, tabList.getTabAt(1));

        // Act:
        tabModel.detachTabForReparenting(tab1);

        // Assert:
        assertEquals(1, tabModel.getCount());
        assertEquals(1, tabList.getCount());
        assertEquals(tab2, tabList.getTabAt(0));

        // Cleanup:
        tabModel.destroy();
    }

    @Test
    public void testSetTabsMultiSelected_Add() {
        addTabsAndResetObserver(/* count= */ 4);

        Set<Integer> tabsToAdd = new HashSet<>(Arrays.asList(1, 2, 3));
        mTabModel.setTabsMultiSelected(tabsToAdd, /* isSelected= */ true);

        for (int tabId : tabsToAdd) {
            assertTrue(mTabModel.isTabMultiSelected(tabId));
        }
        assertFalse(mTabModel.isTabMultiSelected(4));
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testSetTabsMultiSelected_Remove() {
        addTabsAndResetObserver(/* count= */ 4);
        mTabModel.setTabsMultiSelected(
                new HashSet<>(Arrays.asList(1, 2, 3, 4)), /* isSelected= */ true);
        reset(mTabModelObserver);

        mTabModel.setTabsMultiSelected(new HashSet<>(Arrays.asList(2, 4)), /* isSelected= */ false);

        assertFalse(mTabModel.isTabMultiSelected(2));
        assertFalse(mTabModel.isTabMultiSelected(4));
        assertTrue(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(3));
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testClearMultiSelection_WithNotification() {
        addTabsAndResetObserver(/* count= */ 4);
        mTabModel.setTabsMultiSelected(
                new HashSet<>(Arrays.asList(1, 2, 3)), /* isSelected= */ true);
        reset(mTabModelObserver);

        mTabModel.clearMultiSelection(/* notifyObservers= */ true);

        assertFalse(mTabModel.isTabMultiSelected(2));
        assertFalse(mTabModel.isTabMultiSelected(3));
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testClearMultiSelection_WithoutNotification() {
        addTabsAndResetObserver(/* count= */ 4);
        mTabModel.setTabsMultiSelected(
                new HashSet<>(Arrays.asList(1, 2, 3)), /* isSelected= */ true);
        reset(mTabModelObserver);

        mTabModel.clearMultiSelection(/* notifyObservers= */ false);

        assertFalse(mTabModel.isTabMultiSelected(2));
        assertFalse(mTabModel.isTabMultiSelected(3));
        verify(mTabModelObserver, never()).onTabsSelectionChanged();
    }

    @Test
    public void testIsTabMultiSelected() {
        // The first tab added becomes the active tab.
        addTabsAndResetObserver(/* count= */ 3);
        int currentTabId = mTabModel.getCurrentTabSupplier().get().getId();
        int otherSelectedTabId = 2;
        int unselectedTabId = 3;
        assertTrue(
                "The active tab should always be considered selected.",
                mTabModel.isTabMultiSelected(currentTabId));
        mTabModel.setTabsMultiSelected(
                new HashSet<>(Arrays.asList(currentTabId, otherSelectedTabId)),
                /* isSelected= */ true);

        assertTrue(
                "Tab explicitly added to the set should be selected.",
                mTabModel.isTabMultiSelected(otherSelectedTabId));
        assertTrue(
                "The active tab should always be considered selected.",
                mTabModel.isTabMultiSelected(currentTabId));
        assertFalse(
                "A tab not in the set and not active should not be selected.",
                mTabModel.isTabMultiSelected(unselectedTabId));
    }

    @Test
    public void testGetHighlightedTabs() {
        assertTrue(mTabModel.getHighlightedTabs().isEmpty());

        // The mocked order controller inserts at index 0, so the strip order is tab3, tab2, tab1
        // and tab1 (added first) is the active tab at index 2.
        MockTab tab1 = addTabAtFront(1);
        MockTab tab2 = addTabAtFront(2);
        MockTab tab3 = addTabAtFront(3);
        assertEquals(List.of(tab3, tab2, tab1), mTabModel.getAllTabs());
        assertEquals(List.of(tab1), mTabModel.getHighlightedTabs());

        mTabModel.setTabsMultiSelected(
                new LinkedHashSet<>(Arrays.asList(tab1.getId(), tab3.getId())),
                /* isSelected= */ true);
        assertEquals(List.of(tab1, tab3), mTabModel.getOrderedMultiSelectedTabs());
        assertEquals(List.of(tab3, tab1), mTabModel.getHighlightedTabs());

        mTabModel.clearMultiSelection(/* notifyObservers= */ false);
        mTabModel.destroy();
        assertTrue(mTabModel.getHighlightedTabs().isEmpty());
    }

    @Test
    public void testRemoveTab_MultiSelectedNonActiveTab_ClearsSelectionAndNotifies() {
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ true, new HashSet<>(Arrays.asList(1, 2)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.removeTab(tab2);

        assertEquals(tab1, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(2));
        assertTrue(mTabModel.isTabMultiSelected(1));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(1), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver).tabRemoved(tab2);
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testRemoveTab_UnselectedNonActiveTab_PreservesSelectionWithoutNotifying() {
        setUpMultiSelectedTabs(
                /* tabCount= */ 3, /* isActive= */ true, new LinkedHashSet<>(Arrays.asList(1, 2)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab3 = mTabModel.getTabById(3);

        mTabModel.removeTab(tab3);

        assertEquals(tab1, mTabModel.getCurrentTabSupplier().get());
        assertTrue(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertFalse(mTabModel.isTabMultiSelected(3));
        assertEquals(2, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(1, 2), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver).tabRemoved(tab3);
        verify(mTabModelObserver, never()).onTabsSelectionChanged();
    }

    @Test
    public void testRemoveTab_MultiSelectedActiveTab_ClearsSelectionAndNotifiesOnce() {
        when(mNextTabPolicySupplier.get()).thenReturn(NextTabPolicy.LOCATIONAL);
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ true, new HashSet<>(Arrays.asList(1, 2)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.removeTab(tab1);

        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(2), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver).tabRemoved(tab1);
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testRemoveTab_LastTab_ClearsSelectionAndNotifiesOnce() {
        when(mNextTabPolicySupplier.get()).thenReturn(NextTabPolicy.LOCATIONAL);
        setUpMultiSelectedTabs(/* tabCount= */ 1, /* isActive= */ true, Collections.singleton(1));
        Tab tab1 = mTabModel.getTabById(1);

        mTabModel.removeTab(tab1);

        assertNull(mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertEquals(0, mTabModel.getMultiSelectedTabsCount());
        assertTrue(mTabModel.getOrderedMultiSelectedTabIds().isEmpty());
        verify(mTabModelObserver).tabRemoved(tab1);
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testRemoveTab_LastUnselectedTab_NotifiesOnce() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        when(mNextTabPolicySupplier.get()).thenReturn(NextTabPolicy.LOCATIONAL);
        addTabsAndResetObserver(/* count= */ 1);
        mTabModel.setActive(true);
        Tab tab1 = mTabModel.getTabById(1);

        mTabModel.removeTab(tab1);

        assertNull(mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertEquals(0, mTabModel.getMultiSelectedTabsCount());
        verify(mTabModelObserver).tabRemoved(tab1);
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_MultiSelectedNonActiveTab_ClearsSelectionAndNotifiesOnce() {
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ true, new HashSet<>(Arrays.asList(1, 2)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.closeTabs(TabClosureParams.closeTab(tab2).allowUndo(false).build());

        assertEquals(tab1, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(2));
        assertTrue(mTabModel.isTabMultiSelected(1));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_UnselectedNonActiveTab_PreservesSelectionWithoutNotifying() {
        setUpMultiSelectedTabs(
                /* tabCount= */ 3, /* isActive= */ true, new LinkedHashSet<>(Arrays.asList(1, 2)));
        Tab tab3 = mTabModel.getTabById(3);

        mTabModel.closeTabs(TabClosureParams.closeTab(tab3).allowUndo(false).build());

        assertEquals(2, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(1, 2), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, never()).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_MultiSelectedActiveTab_ClearsSelectionAndNotifiesOnce() {
        when(mNextTabPolicySupplier.get()).thenReturn(NextTabPolicy.LOCATIONAL);
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ true, new HashSet<>(Arrays.asList(1, 2)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(false).build());

        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_InactiveModelActiveTab_NotifiesOnce() {
        // Inactive model: NextTabSelectionUtil returns null, and setIndexInternal clamps to tab2.
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ false, new HashSet<>(Arrays.asList(1, 2)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(false).build());

        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_NextInOtherModel_ClearsMultiSelectionAndNotifies() {
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ false, new LinkedHashSet<>(Arrays.asList(1, 2)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        MockTab nextTab = createMockTab(456, mOtrProfile);
        nextTab.setIsInitialized(true);
        when(mTabModelDelegate.getModel(true)).thenReturn(mIncognitoTabModel);

        mTabModel.closeTabs(
                TabClosureParams.closeTab(tab1)
                        .allowUndo(false)
                        .recommendedNextTab(nextTab)
                        .build());

        // Retain a remaining tab so getCount() stays non-zero, isolating nextIsInOtherModel.
        assertEquals(1, mTabModel.getCount());
        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_NextInOtherModel_UnselectedActiveTab_NotifiesOnce() {
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));
        addTabsAndResetObserver(/* count= */ 2);
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        MockTab nextTab = createMockTab(456, mOtrProfile);
        nextTab.setIsInitialized(true);
        when(mTabModelDelegate.getModel(true)).thenReturn(mIncognitoTabModel);

        mTabModel.closeTabs(
                TabClosureParams.closeTab(tab1)
                        .allowUndo(false)
                        .recommendedNextTab(nextTab)
                        .build());

        assertEquals(1, mTabModel.getCount());
        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testDestroy_ClearsMultiSelectedTabs() {
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ false, new HashSet<>(Arrays.asList(1, 2)));

        mTabModel.destroy();

        assertFalse(mTabModel.isTabMultiSelected(1));
        assertFalse(mTabModel.isTabMultiSelected(2));
        verify(mTabModelObserver, never()).onTabsSelectionChanged();
    }

    @Test
    public void testSetIndex_WithinMultiSelection_PreservesSelection() {
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));
        setUpMultiSelectedTabs(
                /* tabCount= */ 3, /* isActive= */ true, new LinkedHashSet<>(Arrays.asList(1, 2)));
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.setIndex(1, TabSelectionType.FROM_USER);

        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertTrue(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertFalse(mTabModel.isTabMultiSelected(3));
        assertEquals(2, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(1, 2), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver).didSelectTab(tab2, TabSelectionType.FROM_USER, /* lastId= */ 1);
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testSetIndex_OutsideMultiSelection_ClearsSelection() {
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));
        setUpMultiSelectedTabs(
                /* tabCount= */ 3, /* isActive= */ true, new LinkedHashSet<>(Arrays.asList(1, 2)));
        Tab tab3 = mTabModel.getTabById(3);
        int[] countDuringDidSelect = new int[1];
        doAnswer(
                        invocation -> {
                            countDuringDidSelect[0] = mTabModel.getMultiSelectedTabsCount();
                            return null;
                        })
                .when(mTabModelObserver)
                .didSelectTab(eq(tab3), eq(TabSelectionType.FROM_USER), eq(/* lastId= */ 1));

        mTabModel.setIndex(2, TabSelectionType.FROM_USER);

        assertEquals(tab3, mTabModel.getCurrentTabSupplier().get());
        assertEquals(1, countDuringDidSelect[0]);
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertFalse(mTabModel.isTabMultiSelected(2));
        assertTrue(mTabModel.isTabMultiSelected(3));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(3), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();

        // Subsequent multi-select update must preserve the active-tab-in-set invariant.
        mTabModel.setTabsMultiSelected(
                new LinkedHashSet<>(Arrays.asList(3, 1)), /* isSelected= */ true);
        assertEquals(List.of(3, 1), mTabModel.getOrderedMultiSelectedTabIds());
    }

    @Test
    public void testSetIndex_EmptyModel_ClearsStaleMultiSelection() {
        mTabModel.setActive(true);
        mTabModel.setTabsMultiSelected(Collections.singleton(99), /* isSelected= */ true);
        reset(mTabModelObserver);

        mTabModel.setIndex(0, TabSelectionType.FROM_USER);

        assertFalse(mTabModel.isTabMultiSelected(99));
        assertTrue(mTabModel.getOrderedMultiSelectedTabIds().isEmpty());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    private void setUpLocationalCloseWithSelection(Set<Integer> selectedTabIds) {
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));
        when(mNextTabPolicySupplier.get()).thenReturn(NextTabPolicy.LOCATIONAL);
        setUpMultiSelectedTabs(/* tabCount= */ 3, /* isActive= */ true, selectedTabIds);
    }

    private MockTab setUpCrossModelCloseWithSelection(Set<Integer> selectedTabIds) {
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));
        setUpMultiSelectedTabs(/* tabCount= */ 3, /* isActive= */ false, selectedTabIds);
        MockTab nextTab = createMockTab(456, mOtrProfile);
        nextTab.setIsInitialized(true);
        when(mTabModelDelegate.getModel(true)).thenReturn(mIncognitoTabModel);
        return nextTab;
    }

    @Test
    public void testCloseTabs_ActiveTabNextUnselected_ClearsMultiSelection() {
        setUpLocationalCloseWithSelection(new LinkedHashSet<>(Arrays.asList(1, 3)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(false).build());

        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertFalse(mTabModel.isTabMultiSelected(3));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(2), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_ActiveTabNextSelected_PreservesMultiSelection() {
        setUpLocationalCloseWithSelection(new LinkedHashSet<>(Arrays.asList(1, 2, 3)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(false).build());

        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertTrue(mTabModel.isTabMultiSelected(3));
        assertEquals(2, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(2, 3), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_NextInOtherModel_NearbyUnselected_ClearsMultiSelection() {
        MockTab nextTab =
                setUpCrossModelCloseWithSelection(new LinkedHashSet<>(Arrays.asList(1, 3)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.closeTabs(
                TabClosureParams.closeTab(tab1)
                        .allowUndo(false)
                        .recommendedNextTab(nextTab)
                        .build());

        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertFalse(mTabModel.isTabMultiSelected(3));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(2), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testCloseTabs_NextInOtherModel_NearbySelected_PreservesMultiSelection() {
        MockTab nextTab =
                setUpCrossModelCloseWithSelection(new LinkedHashSet<>(Arrays.asList(1, 2, 3)));
        Tab tab1 = mTabModel.getTabById(1);
        Tab tab2 = mTabModel.getTabById(2);

        mTabModel.closeTabs(
                TabClosureParams.closeTab(tab1)
                        .allowUndo(false)
                        .recommendedNextTab(nextTab)
                        .build());

        assertEquals(tab2, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertTrue(mTabModel.isTabMultiSelected(3));
        assertEquals(2, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(2, 3), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testDetachTabForReparenting_ActiveTab_ClearsRemainingSelectionSilently() {
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ false, new LinkedHashSet<>(Arrays.asList(1, 2)));
        Tab tab1 = mTabModel.getTabById(1);

        mTabModel.detachTabForReparenting(tab1);

        assertNull(mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertFalse(mTabModel.isTabMultiSelected(2));
        assertEquals(0, mTabModel.getMultiSelectedTabsCount());
        assertTrue(mTabModel.getOrderedMultiSelectedTabIds().isEmpty());
        verify(mTabModelObserver, never()).onTabsSelectionChanged();
    }

    @Test
    public void testAddTab_Background_PreservesMultiSelection() {
        addTabAfterMultiSelect(
                TabLaunchType.FROM_LONGPRESS_BACKGROUND,
                TabCreationState.LIVE_IN_BACKGROUND,
                /* willOpenInForeground= */ false);
        Tab tab1 = mTabModel.getTabById(1);

        assertEquals(tab1, mTabModel.getCurrentTabSupplier().get());
        assertTrue(mTabModel.isTabMultiSelected(1));
        assertTrue(mTabModel.isTabMultiSelected(2));
        assertFalse(mTabModel.isTabMultiSelected(3));
        assertEquals(2, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(1, 2), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, never()).onTabsSelectionChanged();
    }

    @Test
    public void testAddTab_Foreground_ClearsMultiSelectionAndNotifiesOnce() {
        MockTab foregroundTab =
                addTabAfterMultiSelect(
                        TabLaunchType.FROM_CHROME_UI,
                        TabCreationState.LIVE_IN_FOREGROUND,
                        /* willOpenInForeground= */ true);

        assertEquals(foregroundTab, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(1));
        assertFalse(mTabModel.isTabMultiSelected(2));
        assertTrue(mTabModel.isTabMultiSelected(3));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(3), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, times(1)).onTabsSelectionChanged();
    }

    @Test
    public void testAddTab_FirstBackgroundTabInInactiveModel_ClearsStaleMultiSelection() {
        mTabModel.setTabsMultiSelected(Collections.singleton(99), /* isSelected= */ true);
        reset(mTabModelObserver);
        MockTab firstTab = createMockTab(1, mProfile);
        firstTab.setIsInitialized(true);
        when(mOrderController.willOpenInForeground(
                        TabLaunchType.FROM_RESTORE, /* isNewTabOffTheRecord= */ false))
                .thenReturn(false);

        mTabModel.addTab(
                firstTab,
                /* index= */ 0,
                TabLaunchType.FROM_RESTORE,
                TabCreationState.FROZEN_ON_RESTORE);

        assertEquals(firstTab, mTabModel.getCurrentTabSupplier().get());
        assertFalse(mTabModel.isTabMultiSelected(99));
        assertTrue(mTabModel.isTabMultiSelected(1));
        assertEquals(1, mTabModel.getMultiSelectedTabsCount());
        assertEquals(List.of(1), mTabModel.getOrderedMultiSelectedTabIds());
        verify(mTabModelObserver, never()).onTabsSelectionChanged();
    }

    @Test
    public void testRestoreClosedTabsForUndo_unrestorableStateNotRestored() {
        // An archived snapshot with INVALID_TAB_RESTORE_ENTRY_ID is not restored.
        UndoClosureSnapshot archivedSnapshot =
                UndoClosureSnapshot.forArchived(
                        List.of(createClosedTab(/* id= */ 5, /* wasSelected= */ false)),
                        List.of("sync_id"),
                        /* savedGroupTitle= */ null,
                        /* savedGroupTabCount= */ 0,
                        /* entryId= */ TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID);
        assertArrayEquals(
                new int[] {Tab.INVALID_TAB_ID},
                mTabModel.restoreClosedTabsForUndo(
                        archivedSnapshot,
                        /* reselect= */ true,
                        /* tabGroupUiActionHandler= */ null));

        UndoClosureSnapshot invalidEntryIdSnapshot =
                createSnapshot(
                        TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                        createClosedTab(/* id= */ 5, /* wasSelected= */ false),
                        createClosedTab(/* id= */ 6, /* wasSelected= */ true));
        assertArrayEquals(
                new int[] {Tab.INVALID_TAB_ID, Tab.INVALID_TAB_ID},
                mTabModel.restoreClosedTabsForUndo(
                        invalidEntryIdSnapshot,
                        /* reselect= */ true,
                        /* tabGroupUiActionHandler= */ null));

        UndoClosureSnapshot validSnapshot =
                createSnapshot(ENTRY_ID, createClosedTab(/* id= */ 5, /* wasSelected= */ true));
        mTabModel.destroy();
        mExpectNoJniCalls = true;
        assertArrayEquals(
                new int[] {Tab.INVALID_TAB_ID},
                mTabModel.restoreClosedTabsForUndo(
                        validSnapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null));

        verify(mTabModelDelegate, never()).restoreForUndo(any(), anyInt(), any());
        verify(mScopedStorageBatch, never()).close();
    }

    @Test
    public void testRestoreClosedTabsForUndo_restoresTabsInStorageBatchAndNoReselect() {
        mTabModel.setActive(/* active= */ true);
        MockTab selectedTab = addSelectedTab(/* tabId= */ 1);
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        ENTRY_ID,
                        createClosedTab(/* id= */ 5, /* wasSelected= */ false),
                        createClosedTab(/* id= */ 6, /* wasSelected= */ true));
        MockTab restoredTab1 = createMockTab(/* tabId= */ 105, mProfile);
        MockTab restoredTab2 = createMockTab(/* tabId= */ 106, mProfile);
        int batchGetCountBeforeRestore = mBatchGetCount;
        when(mTabModelDelegate.restoreForUndo(mTabModel, ENTRY_ID, snapshot.tabs))
                .thenAnswer(
                        invocation -> {
                            // The outer restore batch is open while the delegate restores tabs.
                            assertEquals(batchGetCountBeforeRestore + 1, mBatchGetCount);
                            verify(mScopedStorageBatch, never()).close();
                            addRestoredTab(restoredTab1);
                            addRestoredTab(restoredTab2);
                            // Drop the nested addTab batches so only the outer restore batch's
                            // close() is verified.
                            reset(mScopedStorageBatch);
                            return new int[] {105, 106};
                        });

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ false, /* tabGroupUiActionHandler= */ null);

        assertArrayEquals(new int[] {105, 106}, restoredIds);
        assertEquals(restoredTab1, mTabModel.getTabById(105));
        assertEquals(restoredTab2, mTabModel.getTabById(106));
        assertEquals(selectedTab, mTabModel.getCurrentTabSupplier().get());
        verify(mTabModelObserver, never())
                .didSelectTab(any(), eq(TabSelectionType.FROM_UNDO), anyInt());
        verify(mTabModelDelegate).restoreForUndo(mTabModel, ENTRY_ID, snapshot.tabs);
        verifyBatchedAndReset();
    }

    @Test
    public void testRestoreClosedTabsForUndo_reselectsPreviouslySelectedTab() {
        mTabModel.setActive(/* active= */ true);
        addSelectedTab(/* tabId= */ 1);
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        ENTRY_ID,
                        createClosedTab(/* id= */ 5, /* wasSelected= */ false),
                        createClosedTab(/* id= */ 6, /* wasSelected= */ true));
        MockTab restoredTab1 = createMockTab(/* tabId= */ 105, mProfile);
        MockTab restoredTab2 = createMockTab(/* tabId= */ 106, mProfile);
        stubRestoreForUndo(snapshot, restoredTab1, restoredTab2);

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

        assertArrayEquals(new int[] {105, 106}, restoredIds);
        assertEquals(restoredTab2, mTabModel.getCurrentTabSupplier().get());
        assertEquals(mTabModel.indexOf(restoredTab2), mTabModel.index());
        verify(mTabModelObserver)
                .didSelectTab(restoredTab2, TabSelectionType.FROM_UNDO, /* lastId= */ 1);
    }

    @Test
    public void testRestoreClosedTabsForUndo_selectedTabNotRestoredKeepsSelection() {
        mTabModel.setActive(/* active= */ true);
        MockTab selectedTab = addSelectedTab(/* tabId= */ 1);
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        ENTRY_ID,
                        createClosedTab(/* id= */ 5, /* wasSelected= */ false),
                        createClosedTab(/* id= */ 6, /* wasSelected= */ true));
        stubRestoreForUndo(snapshot, createMockTab(/* tabId= */ 105, mProfile), null);

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

        assertArrayEquals(new int[] {105, Tab.INVALID_TAB_ID}, restoredIds);
        assertEquals(selectedTab, mTabModel.getCurrentTabSupplier().get());
        verify(mTabModelObserver, never())
                .didSelectTab(any(), eq(TabSelectionType.FROM_UNDO), anyInt());
    }

    @Test
    public void testRestoreClosedTabsForUndo_noSelectedTabSelectsFirstRestoredTab() {
        mTabModel.setActive(/* active= */ true);
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        ENTRY_ID,
                        createClosedTab(/* id= */ 5, /* wasSelected= */ false),
                        createClosedTab(/* id= */ 6, /* wasSelected= */ false),
                        createClosedTab(/* id= */ 7, /* wasSelected= */ false));
        MockTab restoredTab2 = createMockTab(/* tabId= */ 106, mProfile);
        stubRestoreForUndo(snapshot, null, restoredTab2, createMockTab(/* tabId= */ 107, mProfile));
        assertEquals(TabList.INVALID_TAB_INDEX, mTabModel.index());

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

        assertArrayEquals(new int[] {Tab.INVALID_TAB_ID, 106, 107}, restoredIds);
        assertEquals(restoredTab2, mTabModel.getCurrentTabSupplier().get());
        verify(mTabModelObserver)
                .didSelectTab(
                        restoredTab2, TabSelectionType.FROM_UNDO, /* lastId= */ Tab.INVALID_TAB_ID);
    }

    @Test
    public void testRestoreClosedTabsForUndo_inactiveModelDoesNotFallbackSelect() {
        mTabModel.setActive(/* active= */ false);
        UndoClosureSnapshot snapshot =
                createSnapshot(ENTRY_ID, createClosedTab(/* id= */ 5, /* wasSelected= */ false));
        MockTab restoredTab = createMockTab(/* tabId= */ 105, mProfile);
        stubRestoreForUndo(snapshot, restoredTab);

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

        assertArrayEquals(new int[] {105}, restoredIds);
        assertEquals(restoredTab, mTabModel.getCurrentTabSupplier().get());
        verify(mTabModelDelegate, never()).selectModel(anyBoolean());
        verify(mTabModelObserver, never())
                .didSelectTab(any(), eq(TabSelectionType.FROM_UNDO), anyInt());
    }

    @Test
    public void testRestoreClosedTabsForUndo_wrongLengthDelegateResultReturnsInvalidIds() {
        UndoClosureSnapshot snapshot =
                createSnapshot(
                        ENTRY_ID,
                        createClosedTab(/* id= */ 5, /* wasSelected= */ false),
                        createClosedTab(/* id= */ 6, /* wasSelected= */ true));
        when(mTabModelDelegate.restoreForUndo(mTabModel, ENTRY_ID, snapshot.tabs))
                .thenReturn(new int[] {105});

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

        assertArrayEquals(new int[] {Tab.INVALID_TAB_ID, Tab.INVALID_TAB_ID}, restoredIds);
        verify(mTabModelObserver, never())
                .didSelectTab(any(), eq(TabSelectionType.FROM_UNDO), anyInt());
        verifyBatchedAndReset();
    }

    @Test
    public void testRestoreClosedTabsForUndo_archivedModel() {
        TabCollectionTabModelImpl archivedModel = createArchivedModel();
        archivedModel.addObserver(mTabModelObserver);

        // Even when a snapshot carries reopenable hidden groups, an archived model with
        // INVALID_TAB_RESTORE_ENTRY_ID returns invalid IDs without opening a storage batch.
        UndoClosureSnapshot invalidEntrySnapshot =
                createHidingGroupSnapshot(
                        /* collapsed= */ false,
                        TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                        createClosedTab(
                                /* id= */ 10,
                                HIDDEN_GROUP_ID,
                                /* indexInGroup= */ 0,
                                /* modelIndex= */ 0,
                                /* wasSelected= */ false));
        int batchGetCountBefore = mBatchGetCount;
        assertArrayEquals(
                new int[] {Tab.INVALID_TAB_ID},
                archivedModel.restoreClosedTabsForUndo(
                        invalidEntrySnapshot, /* reselect= */ true, mTabGroupUiActionHandler));
        assertEquals(batchGetCountBefore, mBatchGetCount);
        verify(mScopedStorageBatch, never()).close();

        UndoClosureSnapshot snapshot =
                UndoClosureSnapshot.forArchived(
                        List.of(createClosedTab(/* id= */ 10, /* wasSelected= */ true)),
                        /* savedTabGroupSyncIds= */ Collections.emptyList(),
                        /* savedGroupTitle= */ null,
                        /* savedGroupTabCount= */ 0,
                        ENTRY_ID);
        stubRestoreForUndo(snapshot, createArchivedMockTab(/* tabId= */ 100));

        assertArrayEquals(
                new int[] {100},
                archivedModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, mTabGroupUiActionHandler));
        verifyBatchedAndReset();
        verify(mTabGroupUiActionHandler, never()).openTabGroup(any(), anyInt());
        verify(mTabModelObserver, never())
                .didSelectTab(any(), eq(TabSelectionType.FROM_UNDO), anyInt());
    }

    @Test
    public void testRestoreClosedTabsForUndo_restoresTabGroupBeforeSelection() {
        mTabModel.setActive(/* active= */ true);
        TabGroupId groupId = TabGroupId.generateNew();
        ClosedTab closedTab =
                new ClosedTab(
                        /* id= */ 5,
                        /* title= */ "Tab 5",
                        groupId,
                        /* indexInGroup= */ 0,
                        /* modelIndex= */ 0,
                        /* pinned= */ false,
                        /* wasSelected= */ true);
        UndoClosureSnapshot snapshot = createSnapshot(ENTRY_ID, closedTab);
        MockTab restoredTab = createMockTab(/* tabId= */ 105, mProfile);
        stubRestoreForUndo(snapshot, restoredTab);
        doAnswer(
                        invocation -> {
                            assertEquals(groupId, restoredTab.getTabGroupId());
                            return null;
                        })
                .when(mTabModelObserver)
                .didSelectTab(
                        restoredTab, TabSelectionType.FROM_UNDO, /* lastId= */ Tab.INVALID_TAB_ID);

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

        assertArrayEquals(new int[] {105}, restoredIds);
        assertEquals(groupId, restoredTab.getTabGroupId());
        assertEquals(restoredTab, mTabModel.getCurrentTabSupplier().get());
        verify(mTabCollectionTabModelImplJni)
                .createTabGroup(any(), eq(groupId), any(), anyInt(), anyBoolean());
        verify(mTabModelObserver)
                .didSelectTab(
                        restoredTab, TabSelectionType.FROM_UNDO, /* lastId= */ Tab.INVALID_TAB_ID);
        verify(mScopedStorageBatch, atLeastOnce()).close();
    }

    @Test
    public void testRestoreClosedTabsForUndo_hiddenGroupOnlySnapshotReopensAndReselects() {
        MockTab reopenedTab1 = createMockTab(/* tabId= */ 201, mProfile);
        MockTab reopenedTab2 = createMockTab(/* tabId= */ 202, mProfile);
        setUpHiddenGroupRestore(reopenedTab1, reopenedTab2);
        Tab existingTab1 = mTabs.get(0);
        Tab existingTab2 = mTabs.get(1);
        UndoClosureSnapshot snapshot =
                createHidingGroupSnapshot(
                        /* collapsed= */ true,
                        TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                        createClosedTab(
                                /* id= */ 10,
                                HIDDEN_GROUP_ID,
                                /* indexInGroup= */ 0,
                                /* modelIndex= */ 1,
                                /* wasSelected= */ false),
                        createClosedTab(
                                /* id= */ 11,
                                HIDDEN_GROUP_ID,
                                /* indexInGroup= */ 1,
                                /* modelIndex= */ 2,
                                /* wasSelected= */ true));

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, mTabGroupUiActionHandler);

        assertArrayEquals(new int[] {201, 202}, restoredIds);
        assertEquals(List.of(existingTab1, reopenedTab1, reopenedTab2, existingTab2), mTabs);
        verify(mTabModelDelegate, never()).restoreForUndo(any(), anyInt(), any());
        verify(mTabGroupUiActionHandler)
                .openTabGroup(HIDDEN_GROUP_SYNC_ID, OpeningSource.OPENED_FROM_REVISIT_UI);
        verify(mTabCollectionTabModelImplJni).moveTabGroupTo(any(), eq(REOPENED_GROUP_ID), eq(1));
        assertEquals(reopenedTab2, mTabModel.getCurrentTabSupplier().get());
        verify(mTabModelObserver)
                .didSelectTab(
                        reopenedTab2,
                        TabSelectionType.FROM_UNDO,
                        /* lastId= */ existingTab1.getId());
        verify(mScopedStorageBatch, atLeastOnce()).close();
    }

    @Test
    public void
            testRestoreClosedTabsForUndo_mixedHiddenGroupAndTabRestoreServiceRestoresHiddenGroupFirst() {
        MockTab reopenedGroupTab = createMockTab(/* tabId= */ 201, mProfile);
        MockTab tabRestoreServiceTab0 = createMockTab(/* tabId= */ 300, mProfile);
        MockTab tabRestoreServiceTab1 = createMockTab(/* tabId= */ 301, mProfile);
        setUpHiddenGroupRestore(reopenedGroupTab);
        Tab existingTab1 = mTabs.get(0);
        Tab existingTab2 = mTabs.get(1);
        UndoClosureSnapshot snapshot = createMixedHiddenGroupAndTabRestoreServiceSnapshot();

        when(mTabModelDelegate.restoreForUndo(mTabModel, ENTRY_ID, snapshot.tabs))
                .thenAnswer(
                        inv -> {
                            mTabModel.addTab(
                                    tabRestoreServiceTab0,
                                    /* index= */ 0,
                                    TabLaunchType.FROM_UNDO_CLOSURE,
                                    TabCreationState.LIVE_IN_BACKGROUND);
                            mTabModel.addTab(
                                    tabRestoreServiceTab1,
                                    /* index= */ 2,
                                    TabLaunchType.FROM_UNDO_CLOSURE,
                                    TabCreationState.LIVE_IN_BACKGROUND);
                            return new int[] {300, Tab.INVALID_TAB_ID, 301};
                        });

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, mTabGroupUiActionHandler);

        assertArrayEquals(new int[] {300, 201, 301}, restoredIds);
        assertEquals(
                List.of(
                        tabRestoreServiceTab0,
                        reopenedGroupTab,
                        tabRestoreServiceTab1,
                        existingTab1,
                        existingTab2),
                mTabs);
        InOrder inOrder = inOrder(mTabGroupUiActionHandler, mTabModelDelegate);
        inOrder.verify(mTabGroupUiActionHandler)
                .openTabGroup(HIDDEN_GROUP_SYNC_ID, OpeningSource.OPENED_FROM_REVISIT_UI);
        inOrder.verify(mTabModelDelegate).restoreForUndo(mTabModel, ENTRY_ID, snapshot.tabs);
        assertEquals(tabRestoreServiceTab1, mTabModel.getCurrentTabSupplier().get());
    }

    @Test
    public void
            testRestoreClosedTabsForUndo_mixedHiddenGroupAndTabRestoreServicePartialFailureAdjustsIndex() {
        MockTab reopenedGroupTab = createMockTab(/* tabId= */ 201, mProfile);
        MockTab tabRestoreServiceTab1 = createMockTab(/* tabId= */ 301, mProfile);
        setUpHiddenGroupRestore(reopenedGroupTab);
        Tab existingTab1 = mTabs.get(0);
        Tab existingTab2 = mTabs.get(1);
        UndoClosureSnapshot snapshot = createMixedHiddenGroupAndTabRestoreServiceSnapshot();

        when(mTabModelDelegate.restoreForUndo(mTabModel, ENTRY_ID, snapshot.tabs))
                .thenAnswer(
                        inv -> {
                            // T0 failed to restore, so T1 is inserted at index 1 (after G1 at 0).
                            mTabModel.addTab(
                                    tabRestoreServiceTab1,
                                    /* index= */ 1,
                                    TabLaunchType.FROM_UNDO_CLOSURE,
                                    TabCreationState.LIVE_IN_BACKGROUND);
                            return new int[] {Tab.INVALID_TAB_ID, Tab.INVALID_TAB_ID, 301};
                        });

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, mTabGroupUiActionHandler);

        assertArrayEquals(new int[] {Tab.INVALID_TAB_ID, 201, 301}, restoredIds);
        assertEquals(
                List.of(reopenedGroupTab, tabRestoreServiceTab1, existingTab1, existingTab2),
                mTabs);
    }

    @Test
    public void testSetTabContentManager_NullSkipsThumbnailRemovalAndRebindResumes() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        MockTab tab1 = addTabAtFront(/* tabId= */ 1);
        MockTab tab2 = addTabAtFront(/* tabId= */ 2);

        mTabModel.setTabContentManager(/* tabContentManager= */ null);
        mTabModel.removeTabWithoutDestroy(tab1);
        verify(mTabContentManager, never()).removeTabThumbnail(anyInt());

        TabContentManager newManager = mock(TabContentManager.class);
        mTabModel.setTabContentManager(newManager);
        mTabModel.removeTabWithoutDestroy(tab2);
        verify(newManager).removeTabThumbnail(2);
        verify(mTabContentManager, never()).removeTabThumbnail(anyInt());
    }

    @Test
    public void testGetUserDataHost_destroyedOnTabModelDestroy() {
        UserDataHost userDataHost = mTabModel.getUserDataHost();
        assertNotNull(userDataHost);

        List<UndoClosureSnapshot> received = new ArrayList<>();
        UndoBarCallbackHost.addCallback(mTabModel, received::add);
        assertNotNull(userDataHost.getUserData(UndoBarCallbackHost.class));
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));

        mTabModel.destroy();
        assertNull(mTabModel.getUserDataHost());
        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));
        assertThrows(
                IllegalStateException.class,
                () -> userDataHost.getUserData(UndoBarCallbackHost.class));

        UndoClosureSnapshot snapshot =
                createSnapshot(ENTRY_ID, createClosedTab(/* id= */ 1, /* wasSelected= */ false));
        UndoBarCallbackHost.setPendingClosure(mTabModel, snapshot);
        UndoBarCallbackHost.dispatchPendingClosure(mTabModel, CallbackUtils.emptyRunnable());
        assertTrue(received.isEmpty());

        // Repeated destroy() is a safe no-op.
        mTabModel.destroy();
        assertNull(mTabModel.getUserDataHost());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testUndoBarCallbacks_reentrantDispatchWithRemoval() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        setMockPendingTabClosureManager(mTabModel);
        MockTab tab1 = addTabAtFront(/* tabId= */ 1);
        MockTab tab2 = addTabAtFront(/* tabId= */ 2);

        UndoClosureSnapshot firstSnapshot =
                createSnapshot(
                        ENTRY_ID,
                        createClosedTab(/* id= */ tab1.getId(), /* wasSelected= */ false));
        List<String> events = new ArrayList<>();
        List<UndoClosureSnapshot> selfSnapshots = new ArrayList<>();
        List<UndoClosureSnapshot> trailingSnapshots = new ArrayList<>();

        UndoBarCallback peerCallback =
                snapshot -> {
                    fail("Removed callback should not be invoked");
                    return false;
                };
        UndoBarCallback selfCallback =
                snapshot -> {
                    events.add("selfCallback");
                    selfSnapshots.add(snapshot);
                    assertNull(mTabModel.getTabById(tab1.getId()));
                    assertEquals(1, mTabModel.getCount());
                    UndoBarCallbackHost.removeCallback(mTabModel, peerCallback);
                    return false;
                };
        UndoBarCallback trailingCallback =
                snapshot -> {
                    events.add("trailingCallback");
                    trailingSnapshots.add(snapshot);
                    return true;
                };

        UndoBarCallbackHost.addCallback(mTabModel, selfCallback);
        UndoBarCallbackHost.addCallback(mTabModel, peerCallback);
        UndoBarCallbackHost.addCallback(mTabModel, trailingCallback);

        mTabModel.addObserver(
                new TabModelObserver() {
                    @Override
                    public void onFinishingMultipleTabClosure(
                            List<Tab> tabs,
                            boolean canRestore,
                            @TabClosingSource int closingSource,
                            @Nullable UndoClosureCallback undoCallback,
                            boolean isAllTabs,
                            boolean isUndoable) {
                        events.add("onFinishingMultipleTabClosure");
                        UndoBarCallbackHost.setPendingClosure(mTabModel, firstSnapshot);
                        assertTrue(selfSnapshots.isEmpty());
                        assertTrue(trailingSnapshots.isEmpty());
                    }

                    @Override
                    public void didRemoveTabForClosure(Tab tab) {
                        events.add("didRemoveTabForClosure");
                    }

                    @Override
                    public void onFinishingTabClosure(
                            Tab tab, @TabClosingSource int closingSource) {
                        events.add("onFinishingTabClosure");
                    }

                    @Override
                    public void tabClosureCommitted(Tab tab) {
                        events.add("tabClosureCommitted");
                    }
                });
        mTabModel.addObserver(mTrailingTabModelObserver);

        mTabModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(true).build());

        assertEquals(
                List.of(
                        "onFinishingMultipleTabClosure",
                        "didRemoveTabForClosure",
                        "selfCallback",
                        "trailingCallback",
                        "onFinishingTabClosure",
                        "tabClosureCommitted"),
                events);
        assertEquals(List.of(firstSnapshot), selfSnapshots);
        assertEquals(List.of(firstSnapshot), trailingSnapshots);
        verify(mTrailingTabModelObserver)
                .onFinishingMultipleTabClosure(
                        eq(List.of(tab1)),
                        eq(true),
                        eq(TabClosingSource.UNKNOWN),
                        isNull(),
                        eq(false),
                        eq(true));

        UndoClosureSnapshot secondSnapshot =
                createSnapshot(
                        ENTRY_ID + 1,
                        createClosedTab(/* id= */ tab2.getId(), /* wasSelected= */ false));
        UndoBarCallbackHost.setPendingClosure(mTabModel, secondSnapshot);
        UndoBarCallbackHost.dispatchPendingClosure(mTabModel, CallbackUtils.emptyRunnable());
        assertEquals(List.of(firstSnapshot, secondSnapshot), selfSnapshots);
        assertEquals(List.of(firstSnapshot, secondSnapshot), trailingSnapshots);
        assertSame(secondSnapshot, selfSnapshots.get(1));
        for (UndoClosureSnapshot snapshot : trailingSnapshots) {
            snapshot.cancelCleanup();
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_undoableClosureRework_defersThumbnailDeletionWhenCallbackAccepts() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        setMockPendingTabClosureManager(mTabModel);
        MockTab tab1 = addTabAtFront(/* tabId= */ 1);
        MockTab tab2 = addTabAtFront(/* tabId= */ 2);
        MockTab tab3 = addTabAtFront(/* tabId= */ 3);

        List<UndoClosureSnapshot> captured = new ArrayList<>();
        UndoBarCallbackHost.addCallback(mTabModel, captured::add);
        mTabModel.addObserver(
                new TabModelObserver() {
                    @Override
                    public void onFinishingMultipleTabClosure(
                            List<Tab> tabs,
                            boolean canRestore,
                            @TabClosingSource int closingSource,
                            @Nullable UndoClosureCallback undoCallback,
                            boolean isAllTabs,
                            boolean isUndoable) {
                        ClosedTab[] closedTabs = new ClosedTab[tabs.size()];
                        for (int i = 0; i < tabs.size(); i++) {
                            closedTabs[i] =
                                    createClosedTab(tabs.get(i).getId(), /* wasSelected= */ false);
                        }
                        UndoBarCallbackHost.setPendingClosure(
                                mTabModel, createSnapshot(ENTRY_ID, closedTabs));
                    }
                });

        mTabModel.closeTabs(
                TabClosureParams.closeTabs(List.of(tab1, tab2)).allowUndo(true).build());
        assertEquals(1, captured.size());
        verify(mTabContentManager, never()).removeTabThumbnail(anyInt());

        // Cleanup deletes thumbnails once (idempotent).
        captured.get(0).cleanup();
        verify(mTabContentManager).removeTabThumbnail(1);
        verify(mTabContentManager).removeTabThumbnail(2);
        captured.get(0).cleanup();
        verify(mTabContentManager, times(1)).removeTabThumbnail(1);
        verify(mTabContentManager, times(1)).removeTabThumbnail(2);

        // Cleanup after TabModel.destroy() is a safe no-op.
        mTabModel.closeTabs(TabClosureParams.closeTab(tab3).allowUndo(true).build());
        assertEquals(2, captured.size());
        verify(mTabContentManager, never()).removeTabThumbnail(3);
        mTabModel.destroy();
        captured.get(1).cleanup();
        verify(mTabContentManager, never()).removeTabThumbnail(3);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_undoableClosureRework_deletesThumbnailsWhenDeclinedOrNoSnapshot() {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        setMockPendingTabClosureManager(mTabModel);
        MockTab tab1 = addTabAtFront(/* tabId= */ 1);
        MockTab tab2 = addTabAtFront(/* tabId= */ 2);

        UndoClosureSnapshot declinedSnapshot =
                createSnapshot(ENTRY_ID, createClosedTab(/* id= */ 1, /* wasSelected= */ false));
        UndoBarCallback decliningCallback = snapshot -> false;
        UndoBarCallbackHost.addCallback(mTabModel, decliningCallback);
        mTabModel.addObserver(
                new TabModelObserver() {
                    @Override
                    public void onFinishingMultipleTabClosure(
                            List<Tab> tabs,
                            boolean canRestore,
                            @TabClosingSource int closingSource,
                            @Nullable UndoClosureCallback undoCallback,
                            boolean isAllTabs,
                            boolean isUndoable) {
                        if (tabs.contains(tab1)) {
                            UndoBarCallbackHost.setPendingClosure(mTabModel, declinedSnapshot);
                        }
                    }
                });

        // 1. Callback declines -> deletes immediately and disarms snapshot cleanup.
        mTabModel.closeTabs(TabClosureParams.closeTab(tab1).allowUndo(true).build());
        verify(mTabContentManager, times(1)).removeTabThumbnail(1);
        declinedSnapshot.cleanup();
        verify(mTabContentManager, times(1)).removeTabThumbnail(1);

        // 2. Callback accepts, but no pending snapshot was set -> deletes immediately.
        UndoBarCallbackHost.removeCallback(mTabModel, decliningCallback);
        UndoBarCallbackHost.addCallback(mTabModel, snapshot -> true);
        mTabModel.closeTabs(TabClosureParams.closeTab(tab2).allowUndo(true).build());
        verify(mTabContentManager, times(1)).removeTabThumbnail(2);
    }

    @Test
    public void testRestoreClosedTabsForUndo_remapsBeforeGroupAndSelectionAndRemovesUnrestored() {
        mTabModel.setActive(/* active= */ true);
        addSelectedTab(/* tabId= */ 1);
        TabGroupId groupId = TabGroupId.generateNew();
        ClosedTab restoredClosedTab =
                new ClosedTab(
                        /* id= */ 5,
                        /* title= */ "Tab 5",
                        groupId,
                        /* indexInGroup= */ 0,
                        /* modelIndex= */ 0,
                        /* pinned= */ false,
                        /* wasSelected= */ true);
        ClosedTab unrestoredClosedTab = createClosedTab(/* id= */ 6, /* wasSelected= */ false);
        UndoClosureSnapshot snapshot =
                createSnapshot(ENTRY_ID, restoredClosedTab, unrestoredClosedTab);
        Runnable deferredCleanup = mock(Runnable.class);
        snapshot.setCleanupRunnable(deferredCleanup);

        MockTab restoredTab = createMockTab(/* tabId= */ 105, mProfile);
        stubRestoreForUndo(snapshot, restoredTab, null);
        TabGroupObserver tabGroupObserver = mock(TabGroupObserver.class);
        mTabModel.addTabGroupObserver(tabGroupObserver);

        int[] restoredIds =
                mTabModel.restoreClosedTabsForUndo(
                        snapshot, /* reselect= */ true, /* tabGroupUiActionHandler= */ null);

        assertArrayEquals(new int[] {105, Tab.INVALID_TAB_ID}, restoredIds);
        verify(deferredCleanup, never()).run();
        snapshot.cleanup();
        verify(deferredCleanup, never()).run();

        InOrder inOrder = inOrder(mTabContentManager, tabGroupObserver, mTabModelObserver);
        inOrder.verify(mTabContentManager).remapTabThumbnail(5, 105);
        inOrder.verify(mTabContentManager).removeTabThumbnail(6);
        inOrder.verify(tabGroupObserver).didMergeTabToGroup(eq(restoredTab), anyBoolean());
        inOrder.verify(mTabModelObserver)
                .didSelectTab(restoredTab, TabSelectionType.FROM_UNDO, /* lastId= */ 1);
    }

    @Test
    public void testGetMostRecentlyClosedEntryType_profileShutdownStarted() {
        RecentlyClosedBridgeJni.setInstanceForTesting(mRecentlyClosedBridgeJni);
        when(mProfile.shutdownStarted()).thenReturn(true);

        assertEquals(
                TabModel.RecentlyClosedEntryType.NONE, mTabModel.getMostRecentlyClosedEntryType());
        verify(mRecentlyClosedBridgeJni, never()).init(any(), any());
    }

    private void setUpHiddenGroupRestore(MockTab... reopenedTabs) {
        mTabModel.setActive(/* active= */ true);
        when(mTabCollectionTabModelImplJni.getAllTabs(any()))
                .thenAnswer(inv -> new ArrayList<>(mTabs));
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(inv -> inv.getArgument(1));
        addSelectedTab(/* tabId= */ 1);
        MockTab existingTab2 = createMockTab(/* tabId= */ 2, mProfile);
        mTabModel.addTab(
                existingTab2,
                /* index= */ 1,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_BACKGROUND);
        verifyBatchedAndReset();

        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        SavedTabGroup savedGroup = new SavedTabGroup();
        savedGroup.syncId = HIDDEN_GROUP_SYNC_ID;
        when(mTabGroupSyncService.getGroup(HIDDEN_GROUP_SYNC_ID)).thenReturn(savedGroup);

        doAnswer(
                        inv -> {
                            when(mTabCollectionTabModelImplJni.tabGroupExists(
                                            any(), eq(REOPENED_GROUP_ID)))
                                    .thenReturn(true);
                            for (MockTab reopenedTab : reopenedTabs) {
                                reopenedTab.setTabGroupId(REOPENED_GROUP_ID);
                                mTabModel.addTab(
                                        reopenedTab,
                                        mTabs.size(),
                                        TabLaunchType.FROM_SYNC_BACKGROUND,
                                        TabCreationState.LIVE_IN_BACKGROUND);
                            }
                            savedGroup.localId = new LocalTabGroupId(REOPENED_GROUP_ID);
                            return true;
                        })
                .when(mTabGroupUiActionHandler)
                .openTabGroup(HIDDEN_GROUP_SYNC_ID, OpeningSource.OPENED_FROM_REVISIT_UI);
    }

    private static UndoClosureSnapshot createMixedHiddenGroupAndTabRestoreServiceSnapshot() {
        // Close T0(0), G1(1), T1(2) ahead of surviving existingTab1(3) and existingTab2(4).
        return createHidingGroupSnapshot(
                /* collapsed= */ false,
                ENTRY_ID,
                createClosedTab(
                        /* id= */ 10,
                        /* groupId= */ null,
                        TabList.INVALID_TAB_INDEX,
                        /* modelIndex= */ 0,
                        /* wasSelected= */ false),
                createClosedTab(
                        /* id= */ 20,
                        HIDDEN_GROUP_ID,
                        /* indexInGroup= */ 0,
                        /* modelIndex= */ 1,
                        /* wasSelected= */ false),
                createClosedTab(
                        /* id= */ 30,
                        /* groupId= */ null,
                        TabList.INVALID_TAB_INDEX,
                        /* modelIndex= */ 2,
                        /* wasSelected= */ true));
    }

    @Test
    public void testCloseTabsNavigatedInTimeWindow_skipsNtpLaunchForArchivedModel() {
        TabCollectionTabModelImpl archivedModel = createArchivedModel();
        when(mTabModelDelegate.getModel(false)).thenReturn(archivedModel);
        doAnswer(
                        inv -> {
                            archivedModel.closeTabs(inv.getArgument(0));
                            return true;
                        })
                .when(mTabRemover)
                .closeTabs(any(), eq(false));
        MockTab archivedTab = createArchivedMockTab(1);
        archivedTab.setLastNavigationCommittedTimestampMillis(150);
        archivedModel.addTab(
                archivedTab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.FROZEN_ON_RESTORE);

        archivedModel.closeTabsNavigatedInTimeWindow(100, 200);

        assertEquals(0, archivedModel.getCount());
        verify(mRegularTabCreator, never()).launchNtp(anyInt());
    }

    private static UndoClosureSnapshot createHidingGroupSnapshot(
            boolean collapsed, @TabRestoreEntryId int entryId, ClosedTab... tabs) {
        GroupData groupData =
                new GroupData(
                        "Group",
                        /* color= */ 1,
                        collapsed,
                        /* isHiding= */ true,
                        /* survivesInModel= */ false,
                        HIDDEN_GROUP_SYNC_ID);
        return UndoClosureSnapshot.forTabModel(
                List.of(tabs),
                Map.of(HIDDEN_GROUP_ID, groupData),
                /* isTabGroupSyncEnabled= */ true,
                /* isAllTabs= */ false,
                entryId,
                TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }

    private static ClosedTab createClosedTab(
            @TabId int id,
            @Nullable TabGroupId groupId,
            int indexInGroup,
            int modelIndex,
            boolean wasSelected) {
        return new ClosedTab(
                id,
                /* title= */ "Tab " + id,
                groupId,
                indexInGroup,
                modelIndex,
                /* pinned= */ false,
                wasSelected);
    }

    private void addTabsAndResetObserver(int count) {
        for (int i = 1; i <= count; i++) {
            MockTab tab = createMockTab(i, mProfile);
            tab.setIsInitialized(/* isInitialized= */ true);
            mTabModel.addTab(
                    tab,
                    /* index= */ i - 1,
                    TabLaunchType.FROM_CHROME_UI,
                    TabCreationState.LIVE_IN_FOREGROUND);
            verifyBatchedAndReset();
        }
        reset(mTabModelObserver);
    }

    private void setUpMultiSelectedTabs(
            int tabCount, boolean isActive, Set<Integer> selectedTabIds) {
        when(mTabModelDelegate.getModel(false)).thenReturn(mTabModel);
        addTabsAndResetObserver(tabCount);
        if (isActive) mTabModel.setActive(true);
        mTabModel.setTabsMultiSelected(selectedTabIds, /* isSelected= */ true);
        reset(mTabModelObserver);
    }

    private MockTab addTabAfterMultiSelect(
            @TabLaunchType int launchType,
            @TabCreationState int creationState,
            boolean willOpenInForeground) {
        when(mOrderController.determineInsertionIndex(anyInt(), anyInt(), any()))
                .thenAnswer(invocation -> invocation.getArgument(1));
        setUpMultiSelectedTabs(
                /* tabCount= */ 2, /* isActive= */ true, new LinkedHashSet<>(Arrays.asList(1, 2)));
        MockTab newTab = createMockTab(3, mProfile);
        newTab.setIsInitialized(true);
        // Stub after setUpMultiSelectedTabs so addTabsAndResetObserver() keeps tab 1 active.
        when(mOrderController.willOpenInForeground(launchType, /* isNewTabOffTheRecord= */ false))
                .thenReturn(willOpenInForeground);
        mTabModel.addTab(newTab, /* index= */ 2, launchType, creationState);
        return newTab;
    }

    private void verifyBatchedAndReset() {
        verify(mScopedStorageBatch).close();
        reset(mScopedStorageBatch);
    }

    private MockTab createMockTab(@TabId int tabId, Profile profile) {
        MockTab tab = MockTab.createAndInitialize(tabId, profile);
        tab.setWebContentsOverrideForTesting(mock(WebContents.class));
        return tab;
    }

    private void setMockPendingTabClosureManager(TabCollectionTabModelImpl model) {
        when(mPendingTabClosureManager.getRewoundList()).thenReturn(model);
        model.setPendingTabClosureManagerForTesting(mPendingTabClosureManager);
    }

    /** Creates a tab without WebContents that reports the archived tab model type. */
    private MockTab createArchivedMockTab(@TabId int tabId) {
        MockTab tab =
                new MockTab(tabId, mProfile) {
                    @Override
                    public @TabModelType int getTabModelType() {
                        return TabModelType.ARCHIVED;
                    }
                };
        tab.initialize(
                /* parent= */ null,
                /* creationState= */ null,
                /* loadUrlParams= */ null,
                /* title= */ null,
                /* webContents= */ null,
                /* delegateFactory= */ null,
                /* initiallyHidden= */ false,
                /* tabState= */ null,
                /* initializeRenderer= */ false,
                /* isPinned= */ false);
        return tab;
    }

    private MockTab addTabAtFront(@TabId int tabId) {
        MockTab tab = createMockTab(tabId, mProfile);
        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_BACKGROUND);
        return tab;
    }

    private TabCollectionTabModelImpl createStandardModel(Profile profile, boolean supportUndo) {
        return new TabCollectionTabModelImpl(
                profile,
                ActivityType.TABBED,
                /* customTabProfileType= */ null,
                TabModelType.STANDARD,
                mRegularTabCreator,
                mIncognitoTabCreator,
                mOrderController,
                mTabContentManager,
                mNextTabPolicySupplier,
                mTabModelDelegate,
                mAsyncTabParamsManager,
                mTabRemover,
                mTabUngrouper,
                () -> {
                    mBatchGetCount++;
                    return mScopedStorageBatch;
                },
                supportUndo);
    }

    /** Replaces {@link #mTabModel} with an archived model backed by {@link #mTabs}. */
    private TabCollectionTabModelImpl createArchivedModel() {
        mTabModel.removeObserver(mTabModelObserver);
        mTabModel.destroy();

        when(mTabModelJniBridgeJni.init(
                        any(TabModelJniBridge.class),
                        eq(mProfile),
                        eq(ActivityType.TABBED),
                        eq(null),
                        eq(TabModelType.ARCHIVED)))
                .thenAnswer(inv -> JniUniquePtr.createForTesting(TAB_MODEL_JNI_BRIDGE_PTR));
        mTabModel =
                new TabCollectionTabModelImpl(
                        mProfile,
                        ActivityType.TABBED,
                        /* customTabProfileType= */ null,
                        TabModelType.ARCHIVED,
                        mRegularTabCreator,
                        mIncognitoTabCreator,
                        mOrderController,
                        mTabContentManager,
                        mNextTabPolicySupplier,
                        mTabModelDelegate,
                        mAsyncTabParamsManager,
                        mTabRemover,
                        mTabUngrouper,
                        () -> {
                            mBatchGetCount++;
                            return mScopedStorageBatch;
                        },
                        /* supportUndo= */ false);
        return mTabModel;
    }

    private TabCollectionTabModelImpl getModel(
            Profile profile, TabModelDelegate tabModelDelegate, ScopedStorageBatch batch) {
        return new TabCollectionTabModelImpl(
                profile,
                ActivityType.CUSTOM_TAB,
                CustomTabProfileType.REGULAR,
                TabModelType.STANDARD,
                null,
                null,
                mOrderController,
                null,
                null,
                tabModelDelegate,
                mAsyncTabParamsManager,
                null,
                mTabUngrouper,
                () -> batch,
                false);
    }

    private MockTab addSelectedTab(@TabId int tabId) {
        MockTab tab = createMockTab(tabId, mProfile);
        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_CHROME_UI,
                TabCreationState.LIVE_IN_FOREGROUND);
        verifyBatchedAndReset();
        mTabModel.setIndex(mTabModel.indexOf(tab), TabSelectionType.FROM_USER);
        verifyBatchedAndReset();
        assertEquals(tab, mTabModel.getCurrentTabSupplier().get());
        return tab;
    }

    /**
     * Stubs the delegate to add {@code restoredTabs} to the model, using the same indexing as
     * {@code snapshot.tabs}. A null entry means the tab at that placement index is not restored.
     */
    private void stubRestoreForUndo(UndoClosureSnapshot snapshot, MockTab... restoredTabs) {
        when(mTabModelDelegate.restoreForUndo(mTabModel, snapshot.entryId, snapshot.tabs))
                .thenAnswer(
                        invocation -> {
                            int[] restoredIds = new int[restoredTabs.length];
                            for (int i = 0; i < restoredTabs.length; i++) {
                                MockTab tab = restoredTabs[i];
                                if (tab == null) {
                                    restoredIds[i] = Tab.INVALID_TAB_ID;
                                    continue;
                                }
                                addRestoredTab(tab);
                                restoredIds[i] = tab.getId();
                            }
                            // Drop the nested addTab batches so only the outer restore batch's
                            // close() is verified.
                            reset(mScopedStorageBatch);
                            return restoredIds;
                        });
    }

    private void addRestoredTab(MockTab tab) {
        // The mocked order controller inserts at index 0 regardless of the requested index.
        mTabModel.addTab(
                tab,
                /* index= */ 0,
                TabLaunchType.FROM_UNDO_CLOSURE,
                TabCreationState.LIVE_IN_BACKGROUND);
    }

    private static UndoClosureSnapshot createSnapshot(
            @TabRestoreEntryId int entryId, ClosedTab... tabs) {
        return UndoClosureSnapshot.forTabModel(
                List.of(tabs),
                /* groups= */ Collections.emptyMap(),
                /* isTabGroupSyncEnabled= */ false,
                /* isAllTabs= */ false,
                entryId,
                TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }

    private static ClosedTab createClosedTab(@TabId int id, boolean wasSelected) {
        return new ClosedTab(
                id,
                /* title= */ "Tab " + id,
                /* groupId= */ null,
                /* indexInGroup= */ TabList.INVALID_TAB_INDEX,
                /* modelIndex= */ id,
                /* pinned= */ false,
                wasSelected);
    }
}
