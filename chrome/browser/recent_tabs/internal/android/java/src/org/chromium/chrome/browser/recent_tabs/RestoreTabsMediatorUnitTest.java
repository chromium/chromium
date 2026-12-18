// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.instanceOf;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.CURRENT_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.DETAIL_SCREEN_BACK_CLICK_HANDLER;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.DETAIL_SCREEN_MODEL_LIST;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.DETAIL_SCREEN_TITLE;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.DEVICE_MODEL_LIST;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.HOME_SCREEN_DELEGATE;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.NUM_RESTORABLE_TABS;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.NUM_TABS_DESELECTED;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.REVIEW_TABS_MODEL_LIST;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.REVIEW_TABS_SCREEN_DELEGATE;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.SELECTED_DEVICE;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.DEVICE_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.HOME_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.REVIEW_TABS_SCREEN;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.ScreenType.UNINITIALIZED;
import static org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.VISIBLE;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionWindow;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupMetricsHelper.RestoreTabsOnFRETabGroupRestoreOutcome;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsMetricsHelper.RestoreTabsOnFRERestoredTabsResult;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsProperties.DetailItemType;
import org.chromium.chrome.browser.recent_tabs.ui.ForeignSessionItemProperties;
import org.chromium.chrome.browser.recent_tabs.ui.RestoreTabsDetailScreenCoordinator;
import org.chromium.chrome.browser.recent_tabs.ui.RestoreTabsPromoScreenCoordinator;
import org.chromium.chrome.browser.recent_tabs.ui.TabGroupItemProperties;
import org.chromium.chrome.browser.recent_tabs.ui.TabItemProperties;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.sync_device_info.FormFactor;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;

/** Tests for RestoreTabsMediator. */
@RunWith(BaseRobolectricTestRunner.class)
public class RestoreTabsMediatorUnitTest {
    private static final String RESTORE_TABS_USED = EventConstants.RESTORE_TABS_PROMO_USED;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private RestoreTabsControllerDelegate mDelegate;
    @Mock private ForeignSessionHelper mForeignSessionHelper;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Profile mProfile;
    @Mock private Tracker mTracker;
    @Mock private BottomSheetContent mBottomSheetContent;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJni;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabModel mRegularTabModel;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;

    private PropertyModel mModel = RestoreTabsProperties.createDefaultModel();
    private final RestoreTabsMediator mMediator = new RestoreTabsMediator();

    @Before
    public void setUp() {
        TrackerFactory.setTrackerForTests(mTracker);
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.STANDARD);
        when(mDelegate.getRegularTabModel()).thenReturn(mRegularTabModel);
        when(mDelegate.getTabGroupUiActionHandler()).thenReturn(mTabGroupUiActionHandler);
        mMediator.initialize(mModel, mProfile, mTabCreatorManager, mBottomSheetController);
    }

    @After
    public void tearDown() {
        mMediator.destroy();
        TrackerFactory.setTrackerForTests(null);
        mModel = null;
    }

    @Test
    public void testRestoreTabsMediator_initCreatesValidDefaultModel() {
        Assert.assertEquals(false, mModel.get(VISIBLE));
        Assert.assertNotNull(mModel.get(HOME_SCREEN_DELEGATE));
        assertThat(
                mModel.get(HOME_SCREEN_DELEGATE),
                instanceOf(RestoreTabsPromoScreenCoordinator.Delegate.class));
        Assert.assertNotNull(mModel.get(DETAIL_SCREEN_BACK_CLICK_HANDLER));
        Assert.assertEquals(UNINITIALIZED, mModel.get(CURRENT_SCREEN));
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
        Assert.assertEquals(0, mModel.get(NUM_RESTORABLE_TABS));
    }

    @Test
    public void testRestoreTabsMediator_onDismissed() {
        ForeignSession session =
                new ForeignSession(
                        "tag", "John's iPhone 6", 32L, new ArrayList<>(), FormFactor.PHONE);
        List<ForeignSession> testSessions = new ArrayList<>();
        testSessions.add(session);

        mMediator.showHomeScreen(mForeignSessionHelper, testSessions, mDelegate);
        Assert.assertEquals(true, mModel.get(VISIBLE));
        mMediator.dismiss();
        verify(mDelegate).onDismissed();
        Assert.assertEquals(false, mModel.get(VISIBLE));
    }

    @Test
    public void testRestoreTabsMediator_destroyRemovesObserverAndClearsDelegate() {
        ForeignSession session =
                new ForeignSession(
                        "tag", "John's iPhone 6", 32L, new ArrayList<>(), FormFactor.PHONE);
        List<ForeignSession> testSessions = new ArrayList<>();
        testSessions.add(session);

        mMediator.showHomeScreen(mForeignSessionHelper, testSessions, mDelegate);
        when(mBottomSheetController.requestShowContentWithResult(
                        mBottomSheetContent, /* animate= */ true))
                .thenReturn(ShowContentResult.SHOWN);
        Assert.assertTrue(mMediator.setVisible(/* isVisible= */ true, mBottomSheetContent));

        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);
        verify(mBottomSheetController).addObserver(observerCaptor.capture());

        mMediator.destroy();

        verify(mBottomSheetController).removeObserver(observerCaptor.getValue());
        Assert.assertFalse(mModel.get(VISIBLE));
        mMediator.dismiss();
        verify(mDelegate, never()).onDismissed();
    }

    @Test
    public void testRestoreTabsMediator_isVisible() {
        when(mBottomSheetController.requestShowContentWithResult(mBottomSheetContent, true))
                .thenReturn(ShowContentResult.SHOWN);
        Assert.assertTrue(mMediator.setVisible(true, mBottomSheetContent));
        verify(mBottomSheetController).requestShowContentWithResult(mBottomSheetContent, true);
        verify(mBottomSheetController).addObserver(any(BottomSheetObserver.class));
        verify(mBottomSheetController, never()).removeObserver(any(BottomSheetObserver.class));
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
    }

    @Test
    public void testRestoreTabsMediator_isVisibleQueued() {
        when(mBottomSheetController.requestShowContentWithResult(mBottomSheetContent, true))
                .thenReturn(ShowContentResult.QUEUED);
        Assert.assertFalse(mMediator.setVisible(true, mBottomSheetContent));
        verify(mBottomSheetController).requestShowContentWithResult(mBottomSheetContent, true);
        verify(mBottomSheetController).hideContent(mBottomSheetContent, false);
        verify(mBottomSheetController, never()).addObserver(any(BottomSheetObserver.class));
        verify(mBottomSheetController, never()).removeObserver(any(BottomSheetObserver.class));
    }

    @Test
    public void testRestoreTabsMediator_isVisibleFailed() {
        when(mBottomSheetController.requestShowContentWithResult(mBottomSheetContent, true))
                .thenReturn(ShowContentResult.FAILED);
        Assert.assertFalse(mMediator.setVisible(true, mBottomSheetContent));
        verify(mBottomSheetController).requestShowContentWithResult(mBottomSheetContent, true);
        verify(mBottomSheetController, never()).addObserver(any(BottomSheetObserver.class));
        verify(mBottomSheetController, never()).removeObserver(any(BottomSheetObserver.class));
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
    }

    @Test
    public void testRestoreTabsMediator_isNotVisible() {
        Assert.assertTrue(mMediator.setVisible(false, mBottomSheetContent));
        verify(mBottomSheetController).hideContent(mBottomSheetContent, true);
    }

    @Test
    public void testRestoreTabsMediator_showOptionsUpdatesModel() {
        ForeignSession session =
                new ForeignSession(
                        "tag", "John's iPhone 6", 32L, new ArrayList<>(), FormFactor.PHONE);
        List<ForeignSession> testSessions = new ArrayList<>();
        testSessions.add(session);

        mMediator.showHomeScreen(mForeignSessionHelper, testSessions, mDelegate);
        Assert.assertEquals(true, mModel.get(VISIBLE));
        Assert.assertEquals(HOME_SCREEN, mModel.get(CURRENT_SCREEN));
        Assert.assertEquals(mModel.get(SELECTED_DEVICE), testSessions.get(0));
    }

    @Test
    public void testRestoreTabsMediator_createHomeScreenDelegate() {
        RestoreTabsPromoScreenCoordinator.Delegate delegate = mModel.get(HOME_SCREEN_DELEGATE);

        // Testing the onShowDeviceList member function.
        delegate.onShowDeviceList();
        Assert.assertEquals(DEVICE_SCREEN, mModel.get(CURRENT_SCREEN));

        // Testing the onReviewTabsChosen member function.
        delegate.onReviewTabsChosen();
        Assert.assertEquals(REVIEW_TABS_SCREEN, mModel.get(CURRENT_SCREEN));
    }

    @Test
    public void testRestoreTabsMediator_createHomeScreenDelegateOnAllTabsChosen() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        RestoreTabsPromoScreenCoordinator.Delegate delegate = mModel.get(HOME_SCREEN_DELEGATE);
        mModel.set(VISIBLE, true);

        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        PropertyModel model1 = TabItemProperties.create(/* tab= */ tab1, /* isSelected= */ true);
        tabItems.add(new ListItem(DetailItemType.TAB, model1));
        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model2 = TabItemProperties.create(/* tab= */ tab2, /* isSelected= */ true);
        tabItems.add(new ListItem(DetailItemType.TAB, model2));

        // Only add the selected tab
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(tab1);
        tabs.add(tab2);

        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(window);

        ForeignSession session =
                new ForeignSession("tag", "John's iPhone 6", 32L, windows, FormFactor.PHONE);
        mModel.set(SELECTED_DEVICE, session);
        List<ForeignSession> sessions = new ArrayList<>();
        sessions.add(session);

        mMediator.showHomeScreen(mForeignSessionHelper, sessions, mDelegate);
        delegate.onAllTabsChosen();
        verify(mDelegate).getGTSTabListModelSize();
        verify(mForeignSessionHelper)
                .openForeignSessionTabsAsBackgroundTabs(
                        tabs, mModel.get(SELECTED_DEVICE), mTabCreatorManager);
        verify(mTracker).notifyEvent(eq(RESTORE_TABS_USED));
        Assert.assertEquals(false, mModel.get(VISIBLE));
        verify(mDelegate).scrollGTSToRestoredTabs(0);
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    public void testRestoreTabsMediator_restoreChosenTabs_destroyOnHideStillScrollsGts() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        RestoreTabsPromoScreenCoordinator.Delegate delegate = mModel.get(HOME_SCREEN_DELEGATE);

        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        mModel.get(REVIEW_TABS_MODEL_LIST)
                .add(
                        new ListItem(
                                DetailItemType.TAB,
                                TabItemProperties.create(/* tab= */ tab, /* isSelected= */ true)));

        List<ForeignSessionTab> tabs = List.of(tab);
        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        ForeignSession session =
                new ForeignSession(
                        "tag", "John's iPhone 6", 32L, List.of(window), FormFactor.PHONE);
        List<ForeignSession> sessions = new ArrayList<>();
        sessions.add(session);

        mModel.addObserver(
                (source, key) -> {
                    if (key == VISIBLE && !mModel.get(VISIBLE)) {
                        mMediator.destroy();
                    }
                });
        mMediator.showHomeScreen(mForeignSessionHelper, sessions, mDelegate);

        try {
            delegate.onAllTabsChosen();
        } finally {
            RestoreTabsMetricsHelper.setPromoShownCount(0);
        }

        verify(mDelegate).scrollGTSToRestoredTabs(0);
    }

    @Test
    public void testRestoreTabsMediator_setDeviceListItemsNoSelection() {
        ForeignSession session1 =
                new ForeignSession(
                        "tag1", "John's iPhone 6", 32L, new ArrayList<>(), FormFactor.PHONE);
        ForeignSession session2 =
                new ForeignSession(
                        "tag2", "John's iPhone 7", 33L, new ArrayList<>(), FormFactor.PHONE);
        List<ForeignSession> testSessions = new ArrayList<>();
        testSessions.add(session1);
        testSessions.add(session2);

        mMediator.setDeviceListItems(testSessions);

        Assert.assertEquals(mModel.get(SELECTED_DEVICE), testSessions.get(0));
    }

    @Test
    public void testRestoreTabsMediator_setDeviceListItemsSelection() {
        ForeignSession session1 =
                new ForeignSession(
                        "tag1", "John's iPhone 6", 32L, new ArrayList<>(), FormFactor.PHONE);
        ForeignSession session2 =
                new ForeignSession(
                        "tag2", "John's iPhone 7", 33L, new ArrayList<>(), FormFactor.PHONE);
        List<ForeignSession> testSessions = new ArrayList<>();
        testSessions.add(session1);
        testSessions.add(session2);

        mModel.set(SELECTED_DEVICE, session2);

        mMediator.setDeviceListItems(testSessions);

        // Resulting selected device sorted based on recent modified time.
        Assert.assertEquals(mModel.get(SELECTED_DEVICE), testSessions.get(0));
        Assert.assertEquals(testSessions.get(0).tag, session2.tag);
        Assert.assertEquals(testSessions.get(0).name, session2.name);
        Assert.assertEquals(testSessions.get(0).modifiedTime, session2.modifiedTime);
        Assert.assertEquals(testSessions.get(0).formFactor, session2.formFactor);
    }

    @Test
    public void testRestoreTabsMediator_setSelectedDeviceItem() {
        ForeignSession session =
                new ForeignSession(
                        "tag", "John's iPhone 6", 32L, new ArrayList<>(), FormFactor.PHONE);
        mMediator.setSelectedDeviceItem(session);

        Assert.assertEquals(mModel.get(SELECTED_DEVICE), session);
    }

    @Test
    public void testRestoreTabsMediator_setSelectedDeviceItemResetsTabList() {
        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model1 = TabItemProperties.create(tab1, false);

        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        tabItems.add(new ListItem(DetailItemType.TAB, model1));

        Assert.assertEquals(1, tabItems.size());

        // Add two new tabs to check they are not the same as the one above.
        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title2", 32L, 32L, 0);
        ForeignSessionTab tab3 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title3", 32L, 32L, 0);
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(tab2);
        tabs.add(tab3);

        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(window);

        ForeignSession session =
                new ForeignSession("tag", "John's iPhone 6", 32L, windows, FormFactor.PHONE);
        mModel.set(NUM_TABS_DESELECTED, 1);
        mMediator.setSelectedDeviceItem(session);

        Assert.assertEquals(mModel.get(SELECTED_DEVICE), session);
        Assert.assertEquals(2, tabItems.size());
        Assert.assertEquals(tabItems.get(0).model.get(TabItemProperties.FOREIGN_SESSION_TAB), tab2);
        Assert.assertEquals(tabItems.get(1).model.get(TabItemProperties.FOREIGN_SESSION_TAB), tab3);
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    public void testRestoreTabsMediator_setCurrentScreenDevices() {
        mMediator.setCurrentScreen(DEVICE_SCREEN);

        Assert.assertEquals(mModel.get(DETAIL_SCREEN_MODEL_LIST), mModel.get(DEVICE_MODEL_LIST));
        Assert.assertEquals(
                mModel.get(DETAIL_SCREEN_TITLE), R.string.restore_tabs_device_screen_sheet_title);
        Assert.assertNull(mModel.get(REVIEW_TABS_SCREEN_DELEGATE));
        Assert.assertEquals(DEVICE_SCREEN, mModel.get(CURRENT_SCREEN));
    }

    @Test
    public void testRestoreTabsMediator_setCurrentScreenReviewTabs() {
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);

        Assert.assertEquals(
                mModel.get(DETAIL_SCREEN_MODEL_LIST), mModel.get(REVIEW_TABS_MODEL_LIST));
        Assert.assertNotNull(mModel.get(REVIEW_TABS_SCREEN_DELEGATE));
        Assert.assertEquals(
                mModel.get(DETAIL_SCREEN_TITLE),
                R.string.restore_tabs_review_tabs_screen_sheet_title);
        assertThat(
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE),
                instanceOf(RestoreTabsDetailScreenCoordinator.Delegate.class));
        Assert.assertEquals(REVIEW_TABS_SCREEN, mModel.get(CURRENT_SCREEN));
    }

    @Test
    public void testRestoreTabsMediator_setCurrentScreenHome() {
        mMediator.setCurrentScreen(HOME_SCREEN);

        Assert.assertNull(mModel.get(DETAIL_SCREEN_MODEL_LIST));
        Assert.assertEquals(HOME_SCREEN, mModel.get(CURRENT_SCREEN));
    }

    @Test
    public void testRestoreTabsMediator_setTabListItems() {
        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(tab);

        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(window);

        ForeignSession session = new ForeignSession("tag", "John's iPhone 6", 32L, windows, 2);
        mModel.set(SELECTED_DEVICE, session);
        mMediator.setTabListItems();

        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        Assert.assertEquals(1, tabItems.size());
        Assert.assertEquals(1, mModel.get(NUM_RESTORABLE_TABS));
    }

    @Test
    public void testRestoreTabsMediator_toggleTabSelectedStateTrue() {
        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model = TabItemProperties.create(tab, true);
        mMediator.toggleTabSelectedState(model);

        Assert.assertEquals(false, model.get(TabItemProperties.IS_SELECTED));
        Assert.assertEquals(1, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    public void testRestoreTabsMediator_toggleTabSelectedStateFalse() {
        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model = TabItemProperties.create(tab, false);
        mMediator.toggleTabSelectedState(model);

        Assert.assertEquals(true, model.get(TabItemProperties.IS_SELECTED));
        Assert.assertEquals(-1, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    public void testRestoreTabsMediator_createReviewTabsScreenDelegate() {
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        RestoreTabsDetailScreenCoordinator.Delegate delegate =
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE);

        // Testing the onChangeSelectionStateForAllTabs function with a deselected tab.
        mModel.set(NUM_RESTORABLE_TABS, 1);
        mModel.set(NUM_TABS_DESELECTED, 1);
        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));

        // Testing the onChangeSelectionStateForAllTabs function with no deselected tabs.
        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        PropertyModel model = TabItemProperties.create(/* tab= */ tab, /* isSelected= */ true);
        tabItems.add(new ListItem(DetailItemType.TAB, model));
        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(mModel.get(NUM_TABS_DESELECTED), tabItems.size());
    }

    @Test
    public void testRestoreTabsMediator_createReviewTabsScreenDelegateOnSelectedTabsChosen() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        mModel.set(VISIBLE, true);
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        RestoreTabsDetailScreenCoordinator.Delegate delegate =
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE);

        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model1 = TabItemProperties.create(/* tab= */ tab1, /* isSelected= */ true);
        tabItems.add(new ListItem(DetailItemType.TAB, model1));
        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model2 = TabItemProperties.create(/* tab= */ tab2, /* isSelected= */ false);
        tabItems.add(new ListItem(DetailItemType.TAB, model2));

        // Only add the selected tab
        List<ForeignSessionTab> tabs = new ArrayList<>();
        tabs.add(tab1);

        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        List<ForeignSessionWindow> windows = new ArrayList<>();
        windows.add(window);

        ForeignSession session =
                new ForeignSession("tag", "John's iPhone 6", 32L, windows, FormFactor.PHONE);
        List<ForeignSession> sessions = new ArrayList<>();
        sessions.add(session);

        mMediator.showHomeScreen(mForeignSessionHelper, sessions, mDelegate);
        delegate.onSelectedTabsChosen();
        verify(mDelegate).getGTSTabListModelSize();
        verify(mForeignSessionHelper)
                .openForeignSessionTabsAsBackgroundTabs(
                        tabs, mModel.get(SELECTED_DEVICE), mTabCreatorManager);
        verify(mTracker).notifyEvent(eq(RESTORE_TABS_USED));
        Assert.assertEquals(false, mModel.get(VISIBLE));
        verify(mDelegate).scrollGTSToRestoredTabs(0);
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    public void testRestoreTabsMediator_toggleTabSelectedStateAllTabsTrueWithDelegate() {
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model1 = TabItemProperties.create(tab1, true);

        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model2 = TabItemProperties.create(tab2, true);

        ForeignSessionTab tab3 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model3 = TabItemProperties.create(tab3, true);

        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        tabItems.add(new ListItem(DetailItemType.TAB, model1));
        tabItems.add(new ListItem(DetailItemType.TAB, model2));
        tabItems.add(new ListItem(DetailItemType.TAB, model3));
        mModel.set(NUM_RESTORABLE_TABS, 3);

        mMediator.toggleTabSelectedState(model1);
        mMediator.toggleTabSelectedState(model2);
        mMediator.toggleTabSelectedState(model3);

        Assert.assertEquals(3, mModel.get(NUM_TABS_DESELECTED));

        RestoreTabsDetailScreenCoordinator.Delegate delegate =
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE);

        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    public void testRestoreTabsMediator_toggleTabSelectedStateAllTabsFalseWithDelegate() {
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model1 = TabItemProperties.create(tab1, false);

        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model2 = TabItemProperties.create(tab2, false);

        ForeignSessionTab tab3 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model3 = TabItemProperties.create(tab3, false);

        mModel.set(NUM_TABS_DESELECTED, 3);
        mModel.set(NUM_RESTORABLE_TABS, 3);
        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        tabItems.add(new ListItem(DetailItemType.TAB, model1));
        tabItems.add(new ListItem(DetailItemType.TAB, model2));
        tabItems.add(new ListItem(DetailItemType.TAB, model3));

        mMediator.toggleTabSelectedState(model1);
        mMediator.toggleTabSelectedState(model2);
        mMediator.toggleTabSelectedState(model3);

        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));

        RestoreTabsDetailScreenCoordinator.Delegate delegate =
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE);

        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(mModel.get(NUM_TABS_DESELECTED), tabItems.size());
    }

    @Test
    public void testRestoreTabsMediator_toggleTabSelectedStateAllTabsMixedWithDelegate() {
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model1 = TabItemProperties.create(tab1, true);

        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model2 = TabItemProperties.create(tab2, false);

        ForeignSessionTab tab3 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model3 = TabItemProperties.create(tab3, true);

        mModel.set(NUM_TABS_DESELECTED, 1);
        mModel.set(NUM_RESTORABLE_TABS, 3);
        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        tabItems.add(new ListItem(DetailItemType.TAB, model1));
        tabItems.add(new ListItem(DetailItemType.TAB, model2));
        tabItems.add(new ListItem(DetailItemType.TAB, model3));

        mMediator.toggleTabSelectedState(model1);
        mMediator.toggleTabSelectedState(model2);
        mMediator.toggleTabSelectedState(model3);

        Assert.assertEquals(2, mModel.get(NUM_TABS_DESELECTED));

        RestoreTabsDetailScreenCoordinator.Delegate delegate =
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE);

        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    public void testRestoreTabsMediator_toggleTabSelectedStateSubsetTabsWithDelegate() {
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model1 = TabItemProperties.create(tab1, true);

        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model2 = TabItemProperties.create(tab2, true);

        ForeignSessionTab tab3 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel model3 = TabItemProperties.create(tab3, true);

        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        tabItems.add(new ListItem(DetailItemType.TAB, model1));
        tabItems.add(new ListItem(DetailItemType.TAB, model2));
        tabItems.add(new ListItem(DetailItemType.TAB, model3));
        mModel.set(NUM_RESTORABLE_TABS, 3);

        mMediator.toggleTabSelectedState(model1);
        mMediator.toggleTabSelectedState(model3);

        Assert.assertEquals(2, mModel.get(NUM_TABS_DESELECTED));

        RestoreTabsDetailScreenCoordinator.Delegate delegate =
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE);

        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    public void testChangeSelectionStateForAllTabs_usesNumRestorableTabsOverListSize() {
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title1", 32L, 32L, 0);
        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_2, "title2", 33L, 33L, 1);
        ModelList tabItems = mModel.get(REVIEW_TABS_MODEL_LIST);
        tabItems.add(new ListItem(DetailItemType.TAB, TabItemProperties.create(tab1, true)));
        tabItems.add(new ListItem(DetailItemType.TAB, TabItemProperties.create(tab2, true)));
        mModel.set(NUM_RESTORABLE_TABS, 5);

        RestoreTabsDetailScreenCoordinator.Delegate delegate =
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE);
        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(5, mModel.get(NUM_TABS_DESELECTED));

        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    public void testChangeSelectionStateForAllTabs_zeroRestorableTabs_isNoOp() {
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title", 32L, 32L, 0);
        PropertyModel tabModel = TabItemProperties.create(tab, true);
        mModel.get(REVIEW_TABS_MODEL_LIST).add(new ListItem(DetailItemType.TAB, tabModel));
        mModel.set(NUM_RESTORABLE_TABS, 0);

        mModel.get(REVIEW_TABS_SCREEN_DELEGATE).onChangeSelectionStateForAllTabs();

        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
        Assert.assertTrue(tabModel.get(TabItemProperties.IS_SELECTED));
    }

    @Test
    public void testRestoreChosenTabs_recordsMetricsUsingNumRestorableTabs() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        ForeignSessionTab tab1 = new ForeignSessionTab(JUnitTestGURLs.URL_1, "title1", 32L, 32L, 0);
        ForeignSessionTab tab2 = new ForeignSessionTab(JUnitTestGURLs.URL_2, "title2", 33L, 33L, 1);
        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, List.of(tab1, tab2));
        ForeignSession session =
                new ForeignSession("tag", "Pixel", 32L, List.of(window), FormFactor.PHONE);
        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        mModel.set(NUM_RESTORABLE_TABS, 4);

        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.RestoreTabsOnFRE.EligibleTabsForRestoreCount", 4)
                        .expectIntRecord("Android.RestoreTabsOnFRE.TabsRestoredCount", 2)
                        .expectIntRecord("Android.RestoreTabsOnFRE.TabsRestoredPercentage", 50)
                        .expectIntRecord(
                                "Android.RestoreTabsOnFRE.RestoredTabsResult",
                                RestoreTabsOnFRERestoredTabsResult.SUBSET)
                        .build()) {
            mModel.get(REVIEW_TABS_SCREEN_DELEGATE).onSelectedTabsChosen();
            watcher.assertExpected();
        } finally {
            RestoreTabsMetricsHelper.setPromoShownCount(0);
        }
    }

    private SavedTabGroup createSavedGroup(
            String syncId,
            String title,
            @TabGroupColorId int color,
            boolean alreadyOpen,
            String... tabGuids) {
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = syncId;
        group.title = title;
        group.color = color;
        if (alreadyOpen) {
            group.localId = new LocalTabGroupId(TabGroupId.fromRawToken(new Token(1L, 2L)));
        }
        for (String guid : tabGuids) {
            SavedTabGroupTab savedTab = new SavedTabGroupTab();
            savedTab.syncId = guid;
            group.savedTabs.add(savedTab);
        }
        return group;
    }

    private ForeignSession setupSessionWithGroups() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);

        SavedTabGroup restorableGroup =
                createSavedGroup("g1", "Shopping", TabGroupColorId.BLUE, false, "t1", "t2");
        SavedTabGroup openGroup =
                createSavedGroup("g2", "Work", TabGroupColorId.RED, true, "t3", "t4");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1", "g2"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(restorableGroup);
        when(mTabGroupSyncService.getGroup("g2")).thenReturn(openGroup);

        List<ForeignSessionTab> tabs =
                List.of(
                        new ForeignSessionTab(JUnitTestGURLs.URL_1, "Loose 1", 1L, 1L, 0),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Shop 1", 2L, 2L, 1, false, "t1"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_3, "Shop 2", 3L, 3L, 2, false, "t2"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Work 1", 4L, 4L, 3, false, "t3"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Work 2", 5L, 5L, 4, false, "t4"),
                        new ForeignSessionTab(JUnitTestGURLs.URL_3, "Loose 2", 6L, 6L, 5));
        ForeignSessionWindow window = new ForeignSessionWindow(31L, 1, tabs);
        ForeignSession session =
                new ForeignSession("tag", "Pixel", 32L, List.of(window), FormFactor.PHONE);
        mModel.set(SELECTED_DEVICE, session);
        mMediator.setTabListItems();
        return session;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testSetTabListItems_flagEnabled_matchesInterleavedGroupsAndLooseTabs() {
        setupSessionWithGroups();

        ModelList items = mModel.get(REVIEW_TABS_MODEL_LIST);
        Assert.assertEquals(4, items.size());
        Assert.assertEquals(DetailItemType.TAB, items.get(0).type);
        Assert.assertEquals(DetailItemType.TAB_GROUP, items.get(1).type);
        Assert.assertEquals("Shopping", items.get(1).model.get(TabGroupItemProperties.TITLE));
        Assert.assertTrue(items.get(1).model.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertFalse(items.get(1).model.get(TabGroupItemProperties.IS_EXPANDED));
        Assert.assertEquals(DetailItemType.TAB_GROUP, items.get(2).type);
        Assert.assertTrue(items.get(2).model.get(TabGroupItemProperties.ALREADY_OPEN));
        Assert.assertFalse(items.get(2).model.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertEquals(DetailItemType.TAB, items.get(3).type);
        Assert.assertEquals(4, mModel.get(NUM_RESTORABLE_TABS));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testToggleGroupExpanded_insertsAndRemovesChildRowsWithoutChangingCounts() {
        setupSessionWithGroups();
        ModelList items = mModel.get(REVIEW_TABS_MODEL_LIST);
        PropertyModel groupModel = items.get(1).model;

        groupModel.get(TabGroupItemProperties.ON_EXPAND_CLICK_LISTENER).onResult(groupModel);
        Assert.assertTrue(groupModel.get(TabGroupItemProperties.IS_EXPANDED));
        Assert.assertEquals(6, items.size());
        Assert.assertEquals(DetailItemType.TAB_GROUP_CHILD, items.get(2).type);
        Assert.assertEquals(DetailItemType.TAB_GROUP_CHILD, items.get(3).type);
        Assert.assertEquals(4, mModel.get(NUM_RESTORABLE_TABS));
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));

        groupModel.get(TabGroupItemProperties.ON_EXPAND_CLICK_LISTENER).onResult(groupModel);
        Assert.assertFalse(groupModel.get(TabGroupItemProperties.IS_EXPANDED));
        Assert.assertEquals(4, items.size());
        Assert.assertEquals(DetailItemType.TAB_GROUP, items.get(2).type);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testToggleGroupSelectedState_updatesDeselectedCountByGroupTabCount() {
        setupSessionWithGroups();
        ModelList items = mModel.get(REVIEW_TABS_MODEL_LIST);
        PropertyModel restorableGroup = items.get(1).model;
        PropertyModel alreadyOpenGroup = items.get(2).model;

        restorableGroup
                .get(TabGroupItemProperties.ON_SELECT_CLICK_LISTENER)
                .onResult(restorableGroup);
        Assert.assertFalse(restorableGroup.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertEquals(2, mModel.get(NUM_TABS_DESELECTED));

        restorableGroup
                .get(TabGroupItemProperties.ON_SELECT_CLICK_LISTENER)
                .onResult(restorableGroup);
        Assert.assertTrue(restorableGroup.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));

        alreadyOpenGroup
                .get(TabGroupItemProperties.ON_SELECT_CLICK_LISTENER)
                .onResult(alreadyOpenGroup);
        Assert.assertFalse(alreadyOpenGroup.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testSelectDeselectAll_withExpandedGroupAndAlreadyOpenGroup() {
        setupSessionWithGroups();
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ModelList items = mModel.get(REVIEW_TABS_MODEL_LIST);
        PropertyModel groupModel = items.get(1).model;
        groupModel.get(TabGroupItemProperties.ON_EXPAND_CLICK_LISTENER).onResult(groupModel);

        RestoreTabsDetailScreenCoordinator.Delegate delegate =
                mModel.get(REVIEW_TABS_SCREEN_DELEGATE);
        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(4, mModel.get(NUM_TABS_DESELECTED));
        Assert.assertFalse(items.get(0).model.get(TabItemProperties.IS_SELECTED));
        Assert.assertFalse(items.get(1).model.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertFalse(items.get(4).model.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertFalse(items.get(5).model.get(TabItemProperties.IS_SELECTED));

        delegate.onChangeSelectionStateForAllTabs();
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
        Assert.assertTrue(items.get(0).model.get(TabItemProperties.IS_SELECTED));
        Assert.assertTrue(items.get(1).model.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertFalse(items.get(4).model.get(TabGroupItemProperties.IS_SELECTED));
        Assert.assertTrue(items.get(5).model.get(TabItemProperties.IS_SELECTED));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreChosenTabs_withExpandedGroup_usesGroupRestorerInSessionOrder() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        ForeignSession session = setupSessionWithGroups();
        List<String> events = new ArrayList<>();
        when(mForeignSessionHelper.openForeignSessionTabsInBackground(
                        any(), eq(session), eq(mRegularTabModel)))
                .thenAnswer(
                        invocation -> {
                            List<ForeignSessionTab> batch = invocation.getArgument(0);
                            for (ForeignSessionTab tab : batch) {
                                events.add("tab:" + tab.title);
                            }
                            return new int[] {101};
                        });
        when(mTabGroupUiActionHandler.openTabGroup(
                        "g1", OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO))
                .thenAnswer(
                        invocation -> {
                            events.add("group:g1");
                            return true;
                        });

        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ModelList items = mModel.get(REVIEW_TABS_MODEL_LIST);
        PropertyModel groupModel = items.get(1).model;
        groupModel.get(TabGroupItemProperties.ON_EXPAND_CLICK_LISTENER).onResult(groupModel);

        mModel.get(REVIEW_TABS_SCREEN_DELEGATE).onSelectedTabsChosen();

        Assert.assertEquals(List.of("tab:Loose 1", "group:g1", "tab:Loose 2"), events);
        verify(mTabGroupUiActionHandler, never())
                .openTabGroup("g2", OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO);
        verify(mForeignSessionHelper, never())
                .openForeignSessionTabsAsBackgroundTabs(any(), any(), any());
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreChosenTabs_nullTabModel_fallsBackToLegacyBatchRestore() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        when(mDelegate.getRegularTabModel()).thenReturn(null);
        when(mDelegate.getTabGroupUiActionHandler()).thenReturn(null);
        ForeignSession session = setupSessionWithGroups();
        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);

        mModel.get(REVIEW_TABS_SCREEN_DELEGATE).onSelectedTabsChosen();

        List<ForeignSessionTab> expectedTabs =
                List.of(
                        session.windows.get(0).tabs.get(0),
                        session.windows.get(0).tabs.get(1),
                        session.windows.get(0).tabs.get(2),
                        session.windows.get(0).tabs.get(5));
        verify(mForeignSessionHelper)
                .openForeignSessionTabsAsBackgroundTabs(expectedTabs, session, mTabCreatorManager);
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreChosenTabs_deselectedGroup_isNotOpened() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        ForeignSession session = setupSessionWithGroups();
        List<String> events = new ArrayList<>();
        when(mForeignSessionHelper.openForeignSessionTabsInBackground(
                        any(), eq(session), eq(mRegularTabModel)))
                .thenAnswer(
                        invocation -> {
                            List<ForeignSessionTab> batch = invocation.getArgument(0);
                            for (ForeignSessionTab tab : batch) {
                                events.add("tab:" + tab.title);
                            }
                            return new int[] {101, 102};
                        });
        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);
        ModelList items = mModel.get(REVIEW_TABS_MODEL_LIST);
        PropertyModel groupModel = items.get(1).model;
        groupModel.get(TabGroupItemProperties.ON_SELECT_CLICK_LISTENER).onResult(groupModel);

        mModel.get(REVIEW_TABS_SCREEN_DELEGATE).onSelectedTabsChosen();

        Assert.assertEquals(List.of("tab:Loose 1", "tab:Loose 2"), events);
        verify(mTabGroupUiActionHandler, never())
                .openTabGroup("g1", OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO);
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testHomeScreenOnAllTabsChosen_withGroups_usesGroupRestorer() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        ForeignSession session = setupSessionWithGroups();
        when(mForeignSessionHelper.openForeignSessionTabsInBackground(
                        any(), eq(session), eq(mRegularTabModel)))
                .thenReturn(new int[] {101});
        when(mTabGroupUiActionHandler.openTabGroup(
                        "g1", OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO))
                .thenReturn(true);

        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);
        mModel.get(HOME_SCREEN_DELEGATE).onAllTabsChosen();

        verify(mTabGroupUiActionHandler)
                .openTabGroup("g1", OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO);
        verify(mTabGroupUiActionHandler, never())
                .openTabGroup("g2", OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO);
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testSetTabListItems_allAlreadyOpenGroups_selectAllIsNoOp() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);

        SavedTabGroup openGroup =
                createSavedGroup("g2", "Work", TabGroupColorId.RED, true, "t3", "t4");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g2"});
        when(mTabGroupSyncService.getGroup("g2")).thenReturn(openGroup);

        List<ForeignSessionTab> tabs =
                List.of(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Work 1", 1L, 1L, 0, false, "t3"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Work 2", 2L, 2L, 1, false, "t4"));
        ForeignSession session =
                new ForeignSession(
                        "tag",
                        "Pixel",
                        32L,
                        List.of(new ForeignSessionWindow(31L, 1, tabs)),
                        FormFactor.PHONE);
        mModel.set(SELECTED_DEVICE, session);
        mMediator.setTabListItems();
        mMediator.setCurrentScreen(REVIEW_TABS_SCREEN);

        Assert.assertEquals(0, mModel.get(NUM_RESTORABLE_TABS));
        mModel.get(REVIEW_TABS_SCREEN_DELEGATE).onChangeSelectionStateForAllTabs();
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
        Assert.assertFalse(
                mModel.get(REVIEW_TABS_MODEL_LIST)
                        .get(0)
                        .model
                        .get(TabGroupItemProperties.IS_SELECTED));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testSwitchDevice_clearsExpandedGroupAndStaleListeners() {
        setupSessionWithGroups();
        ModelList items = mModel.get(REVIEW_TABS_MODEL_LIST);
        PropertyModel staleGroupModel = items.get(1).model;
        staleGroupModel
                .get(TabGroupItemProperties.ON_EXPAND_CLICK_LISTENER)
                .onResult(staleGroupModel);
        staleGroupModel
                .get(TabGroupItemProperties.ON_SELECT_CLICK_LISTENER)
                .onResult(staleGroupModel);
        Assert.assertEquals(6, items.size());
        Assert.assertEquals(2, mModel.get(NUM_TABS_DESELECTED));

        ForeignSessionTab otherTab =
                new ForeignSessionTab(JUnitTestGURLs.URL_1, "Other", 1L, 1L, 9);
        ForeignSession otherDevice =
                new ForeignSession(
                        "other",
                        "Tablet",
                        64L,
                        List.of(new ForeignSessionWindow(31L, 1, List.of(otherTab))),
                        FormFactor.TABLET);
        mMediator.setSelectedDeviceItem(otherDevice);

        Assert.assertEquals(1, items.size());
        Assert.assertEquals(1, mModel.get(NUM_RESTORABLE_TABS));
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));

        staleGroupModel
                .get(TabGroupItemProperties.ON_EXPAND_CLICK_LISTENER)
                .onResult(staleGroupModel);
        staleGroupModel
                .get(TabGroupItemProperties.ON_SELECT_CLICK_LISTENER)
                .onResult(staleGroupModel);
        Assert.assertEquals(1, items.size());
        Assert.assertEquals(0, mModel.get(NUM_TABS_DESELECTED));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testSetDeviceListItems_prefersMostRecentRestorableSessionAndSetsDeviceCounts() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);

        SavedTabGroup openGroup =
                createSavedGroup("g2", "Work", TabGroupColorId.RED, true, "t3", "t4");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g2"});
        when(mTabGroupSyncService.getGroup("g2")).thenReturn(openGroup);

        List<ForeignSessionTab> alreadyOpenTabs =
                List.of(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Work 1", 1L, 1L, 0, false, "t3"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Work 2", 2L, 2L, 1, false, "t4"));
        ForeignSession newestAllOpen =
                new ForeignSession(
                        "newest",
                        "Phone 1",
                        100L,
                        List.of(new ForeignSessionWindow(31L, 1, alreadyOpenTabs)),
                        FormFactor.PHONE);

        List<ForeignSessionTab> mixedTabs =
                List.of(
                        new ForeignSessionTab(JUnitTestGURLs.URL_3, "Loose", 3L, 3L, 2),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Work 1", 1L, 1L, 3, false, "t3"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Work 2", 2L, 2L, 4, false, "t4"));
        ForeignSession olderRestorable =
                new ForeignSession(
                        "older",
                        "Phone 2",
                        50L,
                        List.of(new ForeignSessionWindow(32L, 2, mixedTabs)),
                        FormFactor.PHONE);

        mMediator.setDeviceListItems(new ArrayList<>(List.of(olderRestorable, newestAllOpen)));

        Assert.assertEquals(olderRestorable, mModel.get(SELECTED_DEVICE));
        Assert.assertEquals(1, mModel.get(NUM_RESTORABLE_TABS));
        ModelList deviceItems = mModel.get(DEVICE_MODEL_LIST);
        Assert.assertEquals(2, deviceItems.size());
        Assert.assertEquals(
                0, deviceItems.get(0).model.get(ForeignSessionItemProperties.NUM_RESTORABLE_TABS));
        Assert.assertFalse(deviceItems.get(0).model.get(ForeignSessionItemProperties.IS_SELECTED));
        Assert.assertEquals(
                1, deviceItems.get(1).model.get(ForeignSessionItemProperties.NUM_RESTORABLE_TABS));
        Assert.assertTrue(deviceItems.get(1).model.get(ForeignSessionItemProperties.IS_SELECTED));

        UserActionTester userActionTester = new UserActionTester();
        deviceItems.get(1).model.get(ForeignSessionItemProperties.ON_CLICK_LISTENER).run();
        Assert.assertEquals(
                0, userActionTester.getActionCount("RestoreTabsOnFRE.SelectedNonDefaultDevice"));
        deviceItems.get(0).model.get(ForeignSessionItemProperties.ON_CLICK_LISTENER).run();
        Assert.assertEquals(
                1, userActionTester.getActionCount("RestoreTabsOnFRE.SelectedNonDefaultDevice"));
        userActionTester.tearDown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreChosenTabs_recordsGroupAndDuplicateMetrics() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        ForeignSession session = setupSessionWithGroups();
        when(mForeignSessionHelper.openForeignSessionTabsInBackground(
                        any(), eq(session), eq(mRegularTabModel)))
                .thenReturn(new int[] {101});
        when(mTabGroupUiActionHandler.openTabGroup(
                        "g1", OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO))
                .thenReturn(true);

        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.RestoreTabsOnFRE.TabGroupsRestoredCount", 1)
                        .expectIntRecords(
                                "Android.RestoreTabsOnFRE.TabGroupRestoreOutcome",
                                RestoreTabsOnFRETabGroupRestoreOutcome.OPENED,
                                RestoreTabsOnFRETabGroupRestoreOutcome.SKIPPED_ALREADY_OPEN)
                        .expectIntRecord(
                                "Android.RestoreTabsOnFRE.SavedTabGuidMatchedTabsPercentage", 67)
                        .expectIntRecord(
                                "Android.RestoreTabsOnFRE.DuplicateTabsAfterRestoreCount", 0)
                        .build();

        mModel.get(HOME_SCREEN_DELEGATE).onAllTabsChosen();

        watcher.assertExpected();
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreChosenTabs_flagDisabled_recordsOnlyDuplicateTabsMetric() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        when(mRegularTabModel.getCount()).thenReturn(2);
        when(mRegularTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mRegularTabModel.getTabAt(1)).thenReturn(mTab2);
        when(mTab1.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        when(mTab2.getUrl()).thenReturn(JUnitTestGURLs.URL_1);

        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "Tab", 32L, 32L, 0);
        ForeignSession session =
                new ForeignSession(
                        "tag",
                        "Phone",
                        32L,
                        List.of(new ForeignSessionWindow(31L, 1, List.of(tab))),
                        FormFactor.PHONE);
        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.RestoreTabsOnFRE.TabGroupsRestoredCount")
                        .expectNoRecords("Android.RestoreTabsOnFRE.TabGroupRestoreOutcome")
                        .expectNoRecords(
                                "Android.RestoreTabsOnFRE.SavedTabGuidMatchedTabsPercentage")
                        .expectIntRecord(
                                "Android.RestoreTabsOnFRE.DuplicateTabsAfterRestoreCount", 1)
                        .build();

        mModel.get(HOME_SCREEN_DELEGATE).onAllTabsChosen();

        watcher.assertExpected();
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testRestoreChosenTabs_nullRegularTabModel_recordsNoGroupOrDuplicateMetrics() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        when(mDelegate.getRegularTabModel()).thenReturn(null);

        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "Tab", 32L, 32L, 0);
        ForeignSession session =
                new ForeignSession(
                        "tag",
                        "Phone",
                        32L,
                        List.of(new ForeignSessionWindow(31L, 1, List.of(tab))),
                        FormFactor.PHONE);
        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.RestoreTabsOnFRE.TabGroupsRestoredCount")
                        .expectNoRecords("Android.RestoreTabsOnFRE.TabGroupRestoreOutcome")
                        .expectNoRecords(
                                "Android.RestoreTabsOnFRE.SavedTabGuidMatchedTabsPercentage")
                        .expectNoRecords("Android.RestoreTabsOnFRE.DuplicateTabsAfterRestoreCount")
                        .build();

        mModel.get(HOME_SCREEN_DELEGATE).onAllTabsChosen();

        watcher.assertExpected();
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void
            testRestoreChosenTabs_nonStandardRegularTabModel_recordsNoGroupOrDuplicateMetrics() {
        RestoreTabsMetricsHelper.setPromoShownCount(1);
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.EMPTY);

        ForeignSessionTab tab = new ForeignSessionTab(JUnitTestGURLs.URL_1, "Tab", 32L, 32L, 0);
        ForeignSession session =
                new ForeignSession(
                        "tag",
                        "Phone",
                        32L,
                        List.of(new ForeignSessionWindow(31L, 1, List.of(tab))),
                        FormFactor.PHONE);
        mMediator.showHomeScreen(
                mForeignSessionHelper, new ArrayList<>(List.of(session)), mDelegate);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.RestoreTabsOnFRE.TabGroupsRestoredCount")
                        .expectNoRecords("Android.RestoreTabsOnFRE.TabGroupRestoreOutcome")
                        .expectNoRecords(
                                "Android.RestoreTabsOnFRE.SavedTabGuidMatchedTabsPercentage")
                        .expectNoRecords("Android.RestoreTabsOnFRE.DuplicateTabsAfterRestoreCount")
                        .build();

        mModel.get(HOME_SCREEN_DELEGATE).onAllTabsChosen();

        watcher.assertExpected();
        RestoreTabsMetricsHelper.setPromoShownCount(0);
    }
}
