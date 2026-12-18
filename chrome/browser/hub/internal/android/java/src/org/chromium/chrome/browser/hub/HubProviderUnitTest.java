// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.hub;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.Callback;
import org.chromium.base.supplier.LazyOneshotSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator;
import org.chromium.chrome.browser.ui.actions.button.DisplayButtonData;
import org.chromium.chrome.browser.ui.bottombar.BottomBarHostManager;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeController;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityClient;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.ui.base.TestActivity;

/** Unit tests for {@link HubProvider}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HubProviderUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final SettableNullableObservableSupplier<Tab> mTabSupplierMock =
            ObservableSuppliers.createNullable();
    private final SettableMonotonicObservableSupplier<TabModel> mTabModelSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableNullableObservableSupplier<DisplayButtonData>
            mReferenceButtonDataSupplier = ObservableSuppliers.createNullable();
    private final OneshotSupplierImpl<ProfileProvider> mProfileProviderSupplier =
            new OneshotSupplierImpl<>();
    private final SettableMonotonicObservableSupplier<EdgeToEdgeController> mEdgeToEdgeSupplier =
            ObservableSuppliers.createMonotonic();

    @Mock private Callback<HubManager> mHubManagerCallback;
    @Mock private DisplayButtonData mReferenceButtonData;
    @Mock private TabModel mTabModel;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private Pane mMockTabSwitcherPane;
    @Mock private Pane mMockIncognitoTabSwitcherPane;
    @Mock private Pane mMockBookmarksPane;
    @Mock private BackPressManager mBackPressManagerMock;
    @Mock private MenuOrKeyboardActionController mMenuOrKeyboardActionController;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private BottomBarHostManager mBottomBarHostManager;
    @Mock private MenuButtonCoordinator mMenuButtonCoordinator;
    @Mock private SearchActivityClient mSearchActivityClient;

    private ActivityController<TestActivity> mActivityController;
    private HubProvider mHubProvider;

    @Before
    public void setUp() {
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModelSelector.getModel(true)).thenReturn(mTabModel);
        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(mTabModelSupplier);
        mTabModelSupplier.set(mTabModel);

        mReferenceButtonDataSupplier.set(mReferenceButtonData);
        when(mMockTabSwitcherPane.getPaneId()).thenReturn(PaneId.TAB_SWITCHER);
        when(mMockTabSwitcherPane.getReferenceButtonDataSupplier())
                .thenReturn(mReferenceButtonDataSupplier);
        when(mMockIncognitoTabSwitcherPane.getPaneId()).thenReturn(PaneId.INCOGNITO_TAB_SWITCHER);
        when(mMockIncognitoTabSwitcherPane.getReferenceButtonDataSupplier())
                .thenReturn(mReferenceButtonDataSupplier);
        when(mMockBookmarksPane.getPaneId()).thenReturn(PaneId.BOOKMARKS);
        when(mMockBookmarksPane.getReferenceButtonDataSupplier())
                .thenReturn(mReferenceButtonDataSupplier);

        when(mTabModelSelector.getCurrentTabSupplier()).thenReturn(mTabSupplierMock);
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        onActivity(mActivityController.get());
    }

    @After
    public void tearDown() {
        mActivityController.close();
    }

    private void onActivity(Activity activity) {

        mHubProvider =
                new HubProvider(
                        activity,
                        mProfileProviderSupplier,
                        new DefaultPaneOrderController(),
                        mBackPressManagerMock,
                        mMenuOrKeyboardActionController,
                        () -> mSnackbarManager,
                        () -> mBottomSheetController,
                        mBottomBarHostManager,
                        () -> mTabModelSelector,
                        () -> mMenuButtonCoordinator,
                        mEdgeToEdgeSupplier,
                        mSearchActivityClient,
                        /* xrSpaceModeObservableSupplier= */ null,
                        /* defaultPaneId= */ PaneId.TAB_SWITCHER);
    }

    @Test
    public void testHubProvider() {
        PaneListBuilder builder = mHubProvider.getPaneListBuilder();

        var hubManagerSupplier = mHubProvider.getHubManagerSupplier();
        assertNotNull(hubManagerSupplier);
        assertFalse(hubManagerSupplier.hasValue());
        hubManagerSupplier.onAvailable(mHubManagerCallback);

        builder.registerPane(
                PaneId.TAB_SWITCHER, LazyOneshotSupplier.fromValue(mMockTabSwitcherPane));
        builder.registerPane(
                PaneId.INCOGNITO_TAB_SWITCHER,
                LazyOneshotSupplier.fromValue(mMockIncognitoTabSwitcherPane));
        builder.registerPane(PaneId.BOOKMARKS, LazyOneshotSupplier.fromValue(mMockBookmarksPane));
        assertFalse(builder.isBuilt());

        HubManager hubManager = hubManagerSupplier.get();
        assertNotNull(hubManager);
        assertTrue(hubManagerSupplier.hasValue());
        assertTrue(builder.isBuilt());

        PaneManager paneManager = hubManager.getPaneManager();
        assertNotNull(paneManager);

        RobolectricUtil.runAllBackgroundAndUi();
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);

        paneManager.focusPane(PaneId.TAB_SWITCHER);
        assertEquals(mMockTabSwitcherPane, paneManager.getFocusedPaneSupplier().get());
        verify(mTabModelSelector, never()).commitAllTabClosures();
        verify(mTabModelSelector, never()).selectModel(anyBoolean());

        paneManager.focusPane(PaneId.BOOKMARKS);
        assertEquals(mMockBookmarksPane, paneManager.getFocusedPaneSupplier().get());
        verify(mTabModelSelector, never()).commitAllTabClosures();
        verify(mTabModelSelector, never()).selectModel(anyBoolean());

        paneManager.focusPane(PaneId.INCOGNITO_TAB_SWITCHER);
        assertEquals(mMockIncognitoTabSwitcherPane, paneManager.getFocusedPaneSupplier().get());
        verify(mTabModelSelector).commitAllTabClosures();
        verify(mTabModelSelector).selectModel(true);

        when(mTabModelSelector.isIncognitoSelected()).thenReturn(true);

        paneManager.focusPane(PaneId.TAB_SWITCHER);
        assertEquals(mMockTabSwitcherPane, paneManager.getFocusedPaneSupplier().get());
        verify(mTabModelSelector, times(2)).commitAllTabClosures();
        verify(mTabModelSelector).selectModel(false);

        verify(mHubManagerCallback).bind(any());

        mHubProvider.destroy();
    }

    @Test
    public void testFocusPaneImmediatelyAfterGetSyncsModel() {
        PaneListBuilder builder = mHubProvider.getPaneListBuilder();
        builder.registerPane(
                PaneId.TAB_SWITCHER, LazyOneshotSupplier.fromValue(mMockTabSwitcherPane));
        builder.registerPane(
                PaneId.INCOGNITO_TAB_SWITCHER,
                LazyOneshotSupplier.fromValue(mMockIncognitoTabSwitcherPane));

        HubManager hubManager = mHubProvider.getHubManagerSupplier().get();
        assertNotNull(hubManager);
        when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);

        hubManager.getPaneManager().focusPane(PaneId.INCOGNITO_TAB_SWITCHER);

        verify(mTabModelSelector).commitAllTabClosures();
        verify(mTabModelSelector).selectModel(true);
        mHubProvider.destroy();
    }

    @Test
    public void testHubProviderDestroyBeforeOnAvailable() {
        PaneListBuilder builder = mHubProvider.getPaneListBuilder();

        var hubManagerSupplier = mHubProvider.getHubManagerSupplier();
        assertNotNull(hubManagerSupplier);
        assertFalse(hubManagerSupplier.hasValue());

        builder.registerPane(
                PaneId.TAB_SWITCHER, LazyOneshotSupplier.fromValue(mMockTabSwitcherPane));
        builder.registerPane(
                PaneId.INCOGNITO_TAB_SWITCHER,
                LazyOneshotSupplier.fromValue(mMockIncognitoTabSwitcherPane));
        builder.registerPane(PaneId.BOOKMARKS, LazyOneshotSupplier.fromValue(mMockBookmarksPane));
        assertFalse(builder.isBuilt());

        HubManager hubManager = hubManagerSupplier.get();
        assertNotNull(hubManager);
        assertTrue(hubManagerSupplier.hasValue());
        assertTrue(builder.isBuilt());

        PaneManager paneManager = hubManager.getPaneManager();
        assertNotNull(paneManager);

        // This shouldn't crash.
        mHubProvider.destroy();

        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testHubProviderDestroyBeforeCreation() {
        PaneListBuilder builder = mHubProvider.getPaneListBuilder();

        var hubManagerSupplier = mHubProvider.getHubManagerSupplier();
        assertNotNull(hubManagerSupplier);
        assertFalse(hubManagerSupplier.hasValue());
        hubManagerSupplier.onAvailable(mHubManagerCallback);

        builder.registerPane(
                PaneId.TAB_SWITCHER, LazyOneshotSupplier.fromValue(mMockTabSwitcherPane));
        builder.registerPane(
                PaneId.INCOGNITO_TAB_SWITCHER,
                LazyOneshotSupplier.fromValue(mMockIncognitoTabSwitcherPane));
        builder.registerPane(PaneId.BOOKMARKS, LazyOneshotSupplier.fromValue(mMockBookmarksPane));
        assertFalse(builder.isBuilt());

        assertFalse(hubManagerSupplier.hasValue());
        mHubProvider.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(hubManagerSupplier.hasValue());
        verify(mHubManagerCallback, never()).onResult(any());
        verify(mHubManagerCallback, never()).bind(any());
    }
}
