// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.view.View;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.collaboration.messaging.MessagingBackendServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.hub.LoadHint;
import org.chromium.chrome.browser.hub.PaneManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.ui.actions.button.FullButtonData;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.messaging.MessagingBackendService;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.sync.SyncService;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.function.DoubleConsumer;

/** Unit tests for {@link TabGroupsPane}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({ChromeFeatureList.DATA_SHARING})
public class TabGroupsPaneUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModel mTabModel;
    @Mock private TabCreator mTabCreator;
    @Mock private DoubleConsumer mOnToolbarAlphaChange;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private Profile mProfile;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private DataSharingService mDataSharingService;
    @Mock private CollaborationService mCollaborationService;
    @Mock private MessagingBackendService mMessagingBackendService;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private IdentityManager mIdentityManager;
    @Mock private PaneManager mPaneManager;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock FaviconHelper.Natives mFaviconHelperJniMock;
    @Mock SyncService mSyncService;
    @Mock ModalDialogManager mModalDialogManager;
    @Mock TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock EdgeToEdgeController mEdgeToEdgeController;
    @Mock Tab mTab;

    private final OneshotSupplierImpl<ProfileProvider> mProfileSupplier =
            new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<ModalDialogManager> mModalDialogManagerSupplier =
            new OneshotSupplierImpl<>();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();

    private TabGroupsPane mTabGroupsPane;
    private UserActionTester mUserActionTester;

    @Before
    public void setUp() {
        mUserActionTester = new UserActionTester();
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        when(mFaviconHelperJniMock.init()).thenReturn(1L);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJniMock);
        ApplicationProvider.getApplicationContext().setTheme(R.style.Theme_BrowserUI_DayNight);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        mProfileSupplier.set(mProfileProvider);
        mModalDialogManagerSupplier.set(mModalDialogManager);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        DataSharingServiceFactory.setForTesting(mDataSharingService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        MessagingBackendServiceFactory.setForTesting(mMessagingBackendService);
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        when(mIdentityServicesProvider.getIdentityManager(any())).thenReturn(mIdentityManager);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {});
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        doReturn(true).when(mTabGroupSyncFeaturesJniMock).isTabGroupSyncEnabled(mProfile);
        when(mTabModel.getTabCreator()).thenReturn(mTabCreator);

        // Unused at this level.
        when(mTabGroupSyncService.getVersioningMessageController()).thenReturn(mock());

        mTabGroupsPane =
                new TabGroupsPane(
                        ApplicationProvider.getApplicationContext(),
                        LazyOneshotSupplier.fromValue(mTabModel),
                        mOnToolbarAlphaChange,
                        mProfileSupplier,
                        () -> mPaneManager,
                        () -> mTabGroupUiActionHandler,
                        mModalDialogManagerSupplier,
                        mEdgeToEdgeSupplier,
                        mDataSharingTabManager);
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
    }

    @Test
    public void testNotifyLoadHint() {
        assertEquals(0, mTabGroupsPane.getRootView().getChildCount());

        mTabGroupsPane.notifyLoadHint(LoadHint.HOT);
        assertNotEquals(0, mTabGroupsPane.getRootView().getChildCount());

        mTabGroupsPane.notifyLoadHint(LoadHint.COLD);
        assertEquals(0, mTabGroupsPane.getRootView().getChildCount());
    }

    @Test
    public void testNotifyLoadHint_preview_showsList() {
        mTabGroupsPane.notifyLoadHint(LoadHint.PREVIEW);

        assertNotEquals(0, mTabGroupsPane.getRootView().getChildCount());
    }

    @Test
    public void testNotifyLoadHint_previewThenHot_keepsOneList() {
        mTabGroupsPane.notifyLoadHint(LoadHint.PREVIEW);

        mTabGroupsPane.notifyLoadHint(LoadHint.HOT);

        assertEquals(1, mTabGroupsPane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_WhileHot() {
        mTabGroupsPane.notifyLoadHint(LoadHint.HOT);
        mTabGroupsPane.destroy();
        assertEquals(0, mTabGroupsPane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_WhileCold() {
        mTabGroupsPane.notifyLoadHint(LoadHint.HOT);
        mTabGroupsPane.notifyLoadHint(LoadHint.COLD);
        mTabGroupsPane.destroy();
        assertEquals(0, mTabGroupsPane.getRootView().getChildCount());
    }

    @Test
    public void testDestroy_NoLoadHint() {
        mTabGroupsPane.destroy();
        assertEquals(0, mTabGroupsPane.getRootView().getChildCount());
    }

    @Test
    public void testEdgeToEdgePadAdjuster_BeforeLoadHint() {
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        assertFalse(mEdgeToEdgeSupplier.hasObservers());

        mTabGroupsPane.notifyLoadHint(LoadHint.HOT);
        assertTrue(mEdgeToEdgeSupplier.hasObservers());
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEdgeToEdgeController).registerAdjuster(notNull());
    }

    @Test
    public void testEdgeToEdgePadAdjuster_AfterLoadHint() {
        mTabGroupsPane.notifyLoadHint(LoadHint.HOT);
        assertTrue(mEdgeToEdgeSupplier.hasObservers());

        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(notNull());
    }

    @Test
    public void testEdgeToEdgePadAdjuster_ChangeController() {
        mTabGroupsPane.notifyLoadHint(LoadHint.HOT);
        mEdgeToEdgeSupplier.set(mEdgeToEdgeController);
        verify(mEdgeToEdgeController).registerAdjuster(notNull());

        EdgeToEdgeController controller2 = mock(EdgeToEdgeController.class);
        mEdgeToEdgeSupplier.set(controller2);
        verify(controller2).registerAdjuster(notNull());
        verify(mEdgeToEdgeController).unregisterAdjuster(notNull());
    }

    @Test
    public void testNewTabGroupButtonEnabled() {
        assertNotNull(mTabGroupsPane.getActionButtonDataSupplier().get());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":show_bottom_bar_on_gts/true")
    public void testNewTabGroupButton_BottomBarEnabled() {
        assertNull(mTabGroupsPane.getActionButtonDataSupplier().get());
    }

    @Test
    public void testNewTabGroupButton() {
        when(mTabCreator.createNewTab(any(), anyInt(), any())).thenReturn(mTab);
        FullButtonData actionButtonData = mTabGroupsPane.getActionButtonDataSupplier().get();
        assertNotNull(actionButtonData);

        assertTrue(actionButtonData.canPress());
        View view = new View(ApplicationProvider.getApplicationContext());
        actionButtonData.onPress(view);

        verify(mTabCreator).createNewTab(any(), anyInt(), any());
        verify(mTabModel).createSingleTabGroup(mTab);
        assertEquals(1, mUserActionTester.getActionCount("TabGroups.TabGroupsPane.NewTabGroup"));
    }
}
