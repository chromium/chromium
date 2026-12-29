// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.chrome_item_picker;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.os.Looper;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.page_content_annotations.PageContentExtractionService;
import org.chromium.chrome.browser.page_content_annotations.PageContentExtractionServiceFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModel;
import org.chromium.chrome.browser.tabmodel.IncognitoTabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorItemSelectionId;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabItem;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataObserver;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.RenderWidgetHostView;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Set;

/** Unit tests for TabItemPickerCoordinator. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabItemPickerCoordinatorUnitTest {
    private static final GURL LOCAL_PDF_URL =
            new GURL(
                    "chrome-native://pdf/link?url="
                            + "content%3A%2F%2Fmedia%2Fexternal%2Fdownloads%2F1");

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabWindowManager mTabWindowManager;
    @Mock private Profile mProfile;
    @Mock private TabModelSelectorImpl mTabModelSelector;
    @Mock private Callback<Boolean> mCallback;
    @Mock private TabListEditorCoordinator mTabListEditorCoordinator;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private TabListEditorCoordinator.TabListEditorController mTabListEditorController;
    @Mock private TabModel mRegularTabModel;
    @Mock private PageContentExtractionService mPageContentExtractionService;

    @Mock private SelectionDelegate<TabListEditorItemSelectionId> mSelectionDelegateMock;
    @Captor private ArgumentCaptor<List<Tab>> mTabListCaptor;
    private final ViewGroup mRootView = new FrameLayout(ContextUtils.getApplicationContext());
    private final ViewGroup mContainerView = new FrameLayout(ContextUtils.getApplicationContext());
    private Activity mActivity;
    private OneshotSupplierImpl<Profile> mProfileSupplierImpl;
    private TabItemPickerCoordinator mItemPickerCoordinator;
    private final int mWindowId = 5;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).get();
        mProfileSupplierImpl = new OneshotSupplierImpl<>();
        TabItemPickerCoordinator realCoordinator =
                new TabItemPickerCoordinator(
                        mProfileSupplierImpl,
                        mWindowId,
                        mActivity,
                        mSnackbarManager,
                        mRootView,
                        mContainerView,
                        new ArrayList<Integer>(),
                        TabListEditorCoordinator.UNLIMITED_SELECTION,
                        /* includePdfTabs= */ false,
                        /* includeNtpTabs= */ false,
                        /* shouldShowSelectTabsIph= */ false);
        mItemPickerCoordinator = Mockito.spy(realCoordinator);

        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);

        when(mTabModelSelector.getModel(false)).thenReturn(mRegularTabModel);
        when(mRegularTabModel.index()).thenReturn(0);
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabListEditorCoordinator.getController()).thenReturn(mTabListEditorController);
        doReturn(mTabListEditorCoordinator)
                .when(mItemPickerCoordinator)
                .createTabListEditorCoordinator(any(TabModelSelector.class));

        when(mTabListEditorCoordinator.getSelectionDelegate()).thenReturn(mSelectionDelegateMock);
        when(mTabListEditorController.getHandleBackPressChangedSupplier())
                .thenReturn(ObservableSuppliers.alwaysFalse());

        PageContentExtractionServiceFactory.setForTesting(mPageContentExtractionService);
    }

    @After
    public void tearDown() {
        TabWindowManagerSingleton.setTabWindowManagerForTesting(null);
    }

    private Tab mockTabActiveState(int tabId, boolean isActive) {
        Tab tab = Mockito.mock(Tab.class);
        when(tab.getId()).thenReturn(tabId);
        when(mTabModelSelector.getTabById(tabId)).thenReturn(tab);
        when(tab.isFrozen()).thenReturn(!isActive);
        when(tab.isInitialized()).thenReturn(isActive);
        when(tab.getUrl()).thenReturn(JUnitTestGURLs.URL_1);

        if (isActive) {
            WebContents webContents = Mockito.mock(WebContents.class);
            RenderWidgetHostView rwhv = Mockito.mock(RenderWidgetHostView.class);
            when(tab.getWebContents()).thenReturn(webContents);
            when(webContents.getRenderWidgetHostView()).thenReturn(rwhv);
        } else {
            when(tab.getWebContents()).thenReturn(null);
        }
        return tab;
    }

    @Test
    public void testShowTabItemPicker_SuccessPath() {
        // Mock the window manager to return a valid selector upon request.
        when(TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(mTabModelSelector);

        mItemPickerCoordinator.showTabItemPicker(mCallback);
        mProfileSupplierImpl.set(mProfile);
        shadowOf(Looper.getMainLooper()).idle();

        // Verification 1: The window manager was called correctly.
        verify(TabWindowManagerSingleton.getInstance())
                .requestSelectorWithoutActivity(eq(mWindowId), eq(mProfile));

        // Verification 2: The success callback is called with true.
        verify(mCallback).onResult(true);
    }

    @Test
    public void testShowTabItemPicker_InvalidWindowIdFailsEarly() {
        // Mock coordinator with an invalid window ID
        TabItemPickerCoordinator coordinatorWithInvalidId =
                new TabItemPickerCoordinator(
                        mProfileSupplierImpl,
                        TabWindowManager.INVALID_WINDOW_ID,
                        mActivity,
                        mSnackbarManager,
                        mRootView,
                        mContainerView,
                        new ArrayList<Integer>(),
                        TabListEditorCoordinator.UNLIMITED_SELECTION,
                        /* includePdfTabs= */ false,
                        /* includeNtpTabs= */ false,
                        /* shouldShowSelectTabsIph= */ false);

        coordinatorWithInvalidId.showTabItemPicker(mCallback);
        mProfileSupplierImpl.set(mProfile);
        shadowOf(Looper.getMainLooper()).idle();

        // Verification 1: The window manager should never have been called.
        verify(mTabWindowManager, never())
                .requestSelectorWithoutActivity(anyInt(), any(Profile.class));

        // Verification 2: The success callback is called with false.
        verify(mCallback).onResult(false);
    }

    @Test
    public void testShowTabItemPicker_AcquisitionFailsReturnsNull() {
        // Mock the window manager to explicitly return NULL
        Mockito.when(mTabWindowManager.requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(null);

        mItemPickerCoordinator.showTabItemPicker(mCallback);
        mProfileSupplierImpl.set(mProfile);
        shadowOf(Looper.getMainLooper()).idle();

        // Verification 1: The window manager was called (it ran the core logic)
        verify(mTabWindowManager).requestSelectorWithoutActivity(eq(mWindowId), eq(mProfile));

        // Verification 2: The success callback is called with false.
        verify(mCallback).onResult(false);
    }

    @Test
    public void testOnCachedTabIdsRetrieved_RecordsHistograms() {
        when(TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(mTabModelSelector);
        mProfileSupplierImpl.set(mProfile);

        Tab tabActive1 = mockTabActiveState(1, true);
        Tab tabActive2 = mockTabActiveState(2, true);
        Tab tabCached = mockTabActiveState(3, false);
        Tab tabNeither = mockTabActiveState(4, false);

        List<Tab> allTabs = Arrays.asList(tabActive1, tabActive2, tabCached, tabNeither);
        when(mRegularTabModel.getCount()).thenReturn(allTabs.size());

        when(mRegularTabModel.getTabAt(0)).thenReturn(tabActive1);
        when(mRegularTabModel.getTabAt(1)).thenReturn(tabActive2);
        when(mRegularTabModel.getTabAt(2)).thenReturn(tabCached);
        when(mRegularTabModel.getTabAt(3)).thenReturn(tabNeither);
        when(mRegularTabModel.iterator()).thenReturn(allTabs.iterator());
        when(mTabModelSelector.getModel(false)).thenReturn(mRegularTabModel);

        long[] cachedIdsInput = new long[] {3L};

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.TabItemPicker.ActiveTabs.Count", 2)
                        .expectIntRecord("Android.TabItemPicker.CachedTabs.Count", 1)
                        .build();

        doAnswer(
                        invocation -> {
                            Callback<long[]> callback = invocation.getArgument(0);
                            callback.onResult(cachedIdsInput);
                            return null;
                        })
                .when(mPageContentExtractionService)
                .getAllCachedTabIds(any());

        mItemPickerCoordinator.showTabItemPicker(mCallback);
        shadowOf(Looper.getMainLooper()).idle();

        // Verify expected histogram and that the UI list contains the expected 3 tabs (Active or
        // Cached)
        watcher.assertExpected();
        verify(mTabListEditorController).show(mTabListCaptor.capture(), any(), any());
    }

    @Test
    public void testOnCachedTabIdsRetrieved_BackgroundTabsIncluded() {
        when(TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(mTabModelSelector);
        mProfileSupplierImpl.set(mProfile);

        // Active tab (should be included)
        Tab tabActive = mockTabActiveState(1, true);
        // Cached tab (should be included)
        Tab tabCached = mockTabActiveState(2, false);
        // Background tab (neither active nor cached, should be included)
        Tab tabBackground = mockTabActiveState(3, false);

        List<Tab> allTabs = Arrays.asList(tabActive, tabCached, tabBackground);
        when(mRegularTabModel.getCount()).thenReturn(allTabs.size());
        when(mRegularTabModel.getTabAt(0)).thenReturn(tabActive);
        when(mRegularTabModel.getTabAt(1)).thenReturn(tabCached);
        when(mRegularTabModel.getTabAt(2)).thenReturn(tabBackground);
        when(mRegularTabModel.iterator()).thenReturn(allTabs.iterator());
        when(mTabModelSelector.getModel(false)).thenReturn(mRegularTabModel);

        long[] cachedIdsInput = new long[] {2L};

        doAnswer(
                        invocation -> {
                            Callback<long[]> callback = invocation.getArgument(0);
                            callback.onResult(cachedIdsInput);
                            return null;
                        })
                .when(mPageContentExtractionService)
                .getAllCachedTabIds(any());

        mItemPickerCoordinator.showTabItemPicker(mCallback);
        shadowOf(Looper.getMainLooper()).idle();

        verify(mTabListEditorController).show(mTabListCaptor.capture(), any(), any());
        List<Tab> shownTabs = mTabListCaptor.getValue();

        assertEquals("Should show 3 tabs", 3, shownTabs.size());
        assertTrue("Should contain active tab", shownTabs.contains(tabActive));
        assertTrue("Should contain cached tab", shownTabs.contains(tabCached));
        assertTrue("Should contain background tab", shownTabs.contains(tabBackground));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_UI_DATA_VIRTUALIZATION)
    public void testCreateDataProvider_ShowsOnlyEligibleTabs() {
        when(TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(mTabModelSelector);
        mProfileSupplierImpl.set(mProfile);

        // Tab 2 shares tab 1's group but has a non-http URL, so it isn't eligible.
        TabGroupId groupId = TabGroupId.generateNew();
        Tab eligibleInGroup = mockTabActiveState(1, true);
        Tab ineligibleInGroup = mockTabActiveState(2, true);
        Tab eligibleStandalone = mockTabActiveState(3, true);
        when(eligibleInGroup.getTabGroupId()).thenReturn(groupId);
        when(ineligibleInGroup.getTabGroupId()).thenReturn(groupId);
        when(ineligibleInGroup.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);

        List<Tab> allTabs = Arrays.asList(eligibleInGroup, ineligibleInGroup, eligibleStandalone);
        when(mRegularTabModel.getCount()).thenReturn(allTabs.size());
        for (int i = 0; i < allTabs.size(); i++) {
            when(mRegularTabModel.getTabAt(i)).thenReturn(allTabs.get(i));
        }
        // The picker and the provider each iterate the model.
        when(mRegularTabModel.iterator()).thenAnswer(invocation -> allTabs.iterator());
        when(mRegularTabModel.isTabStateInitialized()).thenReturn(true);
        when(mRegularTabModel.getForegroundTabsSupplier())
                .thenReturn(ObservableSuppliers.createNonNull(List.of()));
        doAnswer(
                        invocation -> {
                            Callback<long[]> callback = invocation.getArgument(0);
                            callback.onResult(new long[0]);
                            return null;
                        })
                .when(mPageContentExtractionService)
                .getAllCachedTabIds(any());

        mItemPickerCoordinator.showTabItemPicker(mCallback);
        shadowOf(Looper.getMainLooper()).idle();

        SettableNullableObservableSupplier<TabModel> tabModelSupplier =
                ObservableSuppliers.createNullable();
        tabModelSupplier.set(mRegularTabModel);
        TabListDataProvider provider = mItemPickerCoordinator.createDataProvider(tabModelSupplier);
        assertNotNull(provider);
        TabListDataObserver observer = Mockito.mock(TabListDataObserver.class);
        provider.addObserver(observer);
        provider.requestDataReset();

        verify(observer)
                .onDataReset(
                        List.of(
                                new TabItem(
                                        1,
                                        /* isSelected= */ true,
                                        /* isPinned= */ false,
                                        /* isMultiSelected= */ false,
                                        /* isInForeground= */ false),
                                new TabItem(
                                        3,
                                        /* isSelected= */ false,
                                        /* isPinned= */ false,
                                        /* isMultiSelected= */ false,
                                        /* isInForeground= */ false)));
        provider.destroy();
    }

    private Tab mockNativePageTab(int tabId, GURL url, boolean isPdf, boolean isOffTheRecord) {
        Tab tab = mockTabActiveState(tabId, true);
        NativePage nativePage = Mockito.mock(NativePage.class);
        when(nativePage.isPdf()).thenReturn(isPdf);
        when(tab.getUrl()).thenReturn(url);
        when(tab.isNativePage()).thenReturn(true);
        when(tab.getNativePage()).thenReturn(nativePage);
        when(tab.isOffTheRecord()).thenReturn(isOffTheRecord);
        return tab;
    }

    private List<Tab> showPickerAndGetShownTabs(
            boolean includePdfTabs,
            boolean includeNtpTabs,
            boolean shouldShowSelectTabsIph,
            ArrayList<Integer> preselectedTabIds,
            TabModel targetModel,
            List<Tab> allTabs) {
        TabItemPickerCoordinator coordinator =
                Mockito.spy(
                        new TabItemPickerCoordinator(
                                mProfileSupplierImpl,
                                mWindowId,
                                mActivity,
                                mSnackbarManager,
                                mRootView,
                                mContainerView,
                                preselectedTabIds,
                                TabListEditorCoordinator.UNLIMITED_SELECTION,
                                includePdfTabs,
                                includeNtpTabs,
                                shouldShowSelectTabsIph));
        doReturn(mTabListEditorCoordinator)
                .when(coordinator)
                .createTabListEditorCoordinator(any(TabModelSelector.class));
        when(TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(mTabModelSelector);
        when(targetModel.iterator()).thenReturn(allTabs.iterator());
        if (targetModel == mRegularTabModel) {
            when(targetModel.getCount()).thenReturn(allTabs.size());
            for (int i = 0; i < allTabs.size(); i++) {
                when(targetModel.getTabAt(i)).thenReturn(allTabs.get(i));
            }
            doAnswer(
                            invocation -> {
                                Callback<long[]> callback = invocation.getArgument(0);
                                callback.onResult(new long[0]);
                                return null;
                            })
                    .when(mPageContentExtractionService)
                    .getAllCachedTabIds(any());
        }

        coordinator.showTabItemPicker(mCallback);
        mProfileSupplierImpl.set(mProfile);
        shadowOf(Looper.getMainLooper()).idle();

        verify(mTabListEditorController).show(mTabListCaptor.capture(), any(), any());
        return mTabListCaptor.getValue();
    }

    @Test
    public void testOnCachedTabIdsRetrieved_LocalPdfTabIncludedWhenRequested() {
        Tab webTab = mockTabActiveState(1, true);
        Tab localPdfTab =
                mockNativePageTab(2, LOCAL_PDF_URL, /* isPdf= */ true, /* isOffTheRecord= */ false);
        Tab ntpTab =
                mockNativePageTab(
                        3,
                        JUnitTestGURLs.NTP_NATIVE_URL,
                        /* isPdf= */ false,
                        /* isOffTheRecord= */ false);
        Tab otrPdfTab =
                mockNativePageTab(4, LOCAL_PDF_URL, /* isPdf= */ true, /* isOffTheRecord= */ true);

        List<Tab> shownTabs =
                showPickerAndGetShownTabs(
                        /* includePdfTabs= */ true,
                        /* includeNtpTabs= */ false,
                        /* shouldShowSelectTabsIph= */ false,
                        /* preselectedTabIds= */ new ArrayList<>(),
                        mRegularTabModel,
                        Arrays.asList(webTab, localPdfTab, ntpTab, otrPdfTab));

        assertEquals(Arrays.asList(webTab, localPdfTab), shownTabs);
    }

    @Test
    public void testOnCachedTabIdsRetrieved_LocalPdfTabExcludedByDefault() {
        Tab webTab = mockTabActiveState(1, true);
        Tab localPdfTab =
                mockNativePageTab(2, LOCAL_PDF_URL, /* isPdf= */ true, /* isOffTheRecord= */ false);

        List<Tab> shownTabs =
                showPickerAndGetShownTabs(
                        /* includePdfTabs= */ false,
                        /* includeNtpTabs= */ false,
                        /* shouldShowSelectTabsIph= */ false,
                        /* preselectedTabIds= */ new ArrayList<>(),
                        mRegularTabModel,
                        Arrays.asList(webTab, localPdfTab));

        assertEquals(Collections.singletonList(webTab), shownTabs);
    }

    @Test
    public void testOnCachedTabIdsRetrieved_NtpTabsIncludedWhenRequested() {
        Tab webTab = mockTabActiveState(1, true);
        Tab nativeNtpTab =
                mockNativePageTab(
                        2,
                        JUnitTestGURLs.NTP_NATIVE_URL,
                        /* isPdf= */ false,
                        /* isOffTheRecord= */ false);
        Tab chromeNtpTab =
                mockNativePageTab(
                        3, JUnitTestGURLs.NTP_URL, /* isPdf= */ false, /* isOffTheRecord= */ false);
        Tab chromeAboutTab =
                mockNativePageTab(
                        4,
                        JUnitTestGURLs.CHROME_ABOUT,
                        /* isPdf= */ false,
                        /* isOffTheRecord= */ false);
        Tab otrNtpTab =
                mockNativePageTab(
                        5,
                        JUnitTestGURLs.NTP_NATIVE_URL,
                        /* isPdf= */ false,
                        /* isOffTheRecord= */ true);

        List<Tab> shownTabs =
                showPickerAndGetShownTabs(
                        /* includePdfTabs= */ false,
                        /* includeNtpTabs= */ true,
                        /* shouldShowSelectTabsIph= */ false,
                        /* preselectedTabIds= */ new ArrayList<>(),
                        mRegularTabModel,
                        Arrays.asList(
                                webTab, nativeNtpTab, chromeNtpTab, chromeAboutTab, otrNtpTab));

        assertEquals(Arrays.asList(webTab, nativeNtpTab, chromeNtpTab), shownTabs);
    }

    @Test
    public void testOnCachedTabIdsRetrieved_NtpTabsExcludedByDefault() {
        Tab webTab = mockTabActiveState(1, true);
        Tab nativeNtpTab =
                mockNativePageTab(
                        2,
                        JUnitTestGURLs.NTP_NATIVE_URL,
                        /* isPdf= */ false,
                        /* isOffTheRecord= */ false);
        Tab chromeNtpTab =
                mockNativePageTab(
                        3, JUnitTestGURLs.NTP_URL, /* isPdf= */ false, /* isOffTheRecord= */ false);

        List<Tab> shownTabs =
                showPickerAndGetShownTabs(
                        /* includePdfTabs= */ false,
                        /* includeNtpTabs= */ false,
                        /* shouldShowSelectTabsIph= */ false,
                        /* preselectedTabIds= */ new ArrayList<>(),
                        mRegularTabModel,
                        Arrays.asList(webTab, nativeNtpTab, chromeNtpTab));

        assertEquals(Collections.singletonList(webTab), shownTabs);
    }

    @Test
    public void testTabModelSelectorDestroyed_FinishesActivity() {
        when(TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(mTabModelSelector);

        mItemPickerCoordinator.showTabItemPicker(mCallback);
        mProfileSupplierImpl.set(mProfile);
        shadowOf(Looper.getMainLooper()).idle();

        ArgumentCaptor<TabModelSelectorObserver> observerCaptor =
                ArgumentCaptor.forClass(TabModelSelectorObserver.class);
        verify(mTabModelSelector).addObserver(observerCaptor.capture());

        observerCaptor.getValue().onDestroyed();

        assertTrue(mActivity.isFinishing());
        verify(mTabModelSelector).removeObserver(observerCaptor.getValue());
    }

    @Test
    public void testIncognitoTabModelEmpty_FinishesActivity() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        IncognitoTabModel incognitoTabModel = Mockito.mock(IncognitoTabModel.class);
        when(mTabModelSelector.getModel(true)).thenReturn(incognitoTabModel);
        when(incognitoTabModel.getProfile()).thenReturn(mProfile);
        when(incognitoTabModel.iterator()).thenReturn(Collections.emptyIterator());

        when(TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(mTabModelSelector);

        mItemPickerCoordinator.showTabItemPicker(mCallback);
        mProfileSupplierImpl.set(mProfile);
        shadowOf(Looper.getMainLooper()).idle();

        ArgumentCaptor<IncognitoTabModelObserver> observerCaptor =
                ArgumentCaptor.forClass(IncognitoTabModelObserver.class);
        verify(incognitoTabModel).addIncognitoObserver(observerCaptor.capture());

        observerCaptor.getValue().didBecomeEmpty();

        assertTrue(mActivity.isFinishing());
        verify(incognitoTabModel).removeIncognitoObserver(observerCaptor.getValue());
    }

    @Test
    public void testDestroyAfterShowAttemptFailure() {
        when(TabWindowManagerSingleton.getInstance()
                        .requestSelectorWithoutActivity(anyInt(), any(Profile.class)))
                .thenReturn(mTabModelSelector);

        MockitoHelper.runWithValue(0, false).when(mItemPickerCoordinator).showTabItemPicker(any());
        mProfileSupplierImpl.set(mProfile);
        shadowOf(Looper.getMainLooper()).idle();

        // Simulate the failure to show the picker.
        mItemPickerCoordinator.showTabItemPicker(mCallback);
        // Destroying the coordinator should not crash.
        mItemPickerCoordinator.destroy();
    }

    @Test
    public void testShowEditorUi_showsSelectTabsIph() {
        showPickerAndGetShownTabs(
                /* includePdfTabs= */ false,
                /* includeNtpTabs= */ false,
                /* shouldShowSelectTabsIph= */ true,
                /* preselectedTabIds= */ new ArrayList<>(),
                mRegularTabModel,
                List.of(mockTabActiveState(1, /* isActive= */ true)));
        verify(mTabListEditorCoordinator).maybeShowSelectTabsIph();
    }

    @Test
    public void testShowEditorUi_emptyTabs_doesNotShowSelectTabsIph() {
        showPickerAndGetShownTabs(
                /* includePdfTabs= */ false,
                /* includeNtpTabs= */ false,
                /* shouldShowSelectTabsIph= */ true,
                /* preselectedTabIds= */ new ArrayList<>(),
                mRegularTabModel,
                Collections.emptyList());
        verify(mTabListEditorCoordinator, never()).maybeShowSelectTabsIph();
    }

    @Test
    public void testShowEditorUi_shouldNotShowSelectTabsIph_doesNotShowIph() {
        showPickerAndGetShownTabs(
                /* includePdfTabs= */ false,
                /* includeNtpTabs= */ false,
                /* shouldShowSelectTabsIph= */ false,
                /* preselectedTabIds= */ new ArrayList<>(),
                mRegularTabModel,
                List.of(mockTabActiveState(1, /* isActive= */ true)));
        verify(mTabListEditorCoordinator, never()).maybeShowSelectTabsIph();
    }

    @Test
    public void testShowEditorUi_preselectedTabs_doesNotShowSelectTabsIph() {
        showPickerAndGetShownTabs(
                /* includePdfTabs= */ false,
                /* includeNtpTabs= */ false,
                /* shouldShowSelectTabsIph= */ true,
                /* preselectedTabIds= */ new ArrayList<>(List.of(1)),
                mRegularTabModel,
                List.of(mockTabActiveState(1, /* isActive= */ true)));
        verify(mTabListEditorCoordinator, never()).maybeShowSelectTabsIph();
    }

    @Test
    public void testShowEditorUi_stalePreselectedTabs_showsSelectTabsIph() {
        showPickerAndGetShownTabs(
                /* includePdfTabs= */ false,
                /* includeNtpTabs= */ false,
                /* shouldShowSelectTabsIph= */ true,
                /* preselectedTabIds= */ new ArrayList<>(List.of(999)),
                mRegularTabModel,
                List.of(mockTabActiveState(1, /* isActive= */ true)));
        verify(mTabListEditorCoordinator).maybeShowSelectTabsIph();
    }

    @Test
    public void testShowEditorUi_preselectedIneligibleTab_isShownAndSelected() {
        Tab webTab = mockTabActiveState(1, /* isActive= */ true);
        Tab preselectedChromeTab =
                mockNativePageTab(
                        2,
                        JUnitTestGURLs.CHROME_ABOUT,
                        /* isPdf= */ false,
                        /* isOffTheRecord= */ false);
        Tab otherChromeTab =
                mockNativePageTab(
                        3,
                        JUnitTestGURLs.CHROME_ABOUT,
                        /* isPdf= */ false,
                        /* isOffTheRecord= */ false);

        List<Tab> shownTabs =
                showPickerAndGetShownTabs(
                        /* includePdfTabs= */ false,
                        /* includeNtpTabs= */ false,
                        /* shouldShowSelectTabsIph= */ true,
                        /* preselectedTabIds= */ new ArrayList<>(List.of(2)),
                        mRegularTabModel,
                        List.of(webTab, preselectedChromeTab, otherChromeTab));

        assertEquals(List.of(webTab, preselectedChromeTab), shownTabs);
        verify(mTabListEditorController)
                .selectTabs(Set.of(TabListEditorItemSelectionId.createTabId(2)));
        verify(mTabListEditorCoordinator, never()).maybeShowSelectTabsIph();
    }

    @Test
    public void testShowEditorUi_preselectedTabNotShown_isNotSelected() {
        // Headless models cannot load background tabs, so tab 2 is open but not shown.
        when(mRegularTabModel.getTabModelType()).thenReturn(TabModelType.HEADLESS);
        Tab activeTab = mockTabActiveState(1, /* isActive= */ true);
        Tab backgroundTab = mockTabActiveState(2, /* isActive= */ false);

        List<Tab> shownTabs =
                showPickerAndGetShownTabs(
                        /* includePdfTabs= */ false,
                        /* includeNtpTabs= */ false,
                        /* shouldShowSelectTabsIph= */ true,
                        /* preselectedTabIds= */ new ArrayList<>(List.of(2, 999)),
                        mRegularTabModel,
                        List.of(activeTab, backgroundTab));

        assertEquals(List.of(activeTab), shownTabs);
        verify(mTabListEditorController).selectTabs(Collections.emptySet());
        verify(mTabListEditorCoordinator).maybeShowSelectTabsIph();
    }

    @Test
    public void testShowEditorUi_offTheRecord_doesNotShowSelectTabsIph() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        IncognitoTabModel incognitoTabModel = Mockito.mock(IncognitoTabModel.class);
        when(mTabModelSelector.getModel(true)).thenReturn(incognitoTabModel);
        when(incognitoTabModel.getProfile()).thenReturn(mProfile);
        List<Tab> expectedTabs = List.of(mockTabActiveState(1, /* isActive= */ true));

        List<Tab> shownTabs =
                showPickerAndGetShownTabs(
                        /* includePdfTabs= */ false,
                        /* includeNtpTabs= */ false,
                        /* shouldShowSelectTabsIph= */ true,
                        /* preselectedTabIds= */ new ArrayList<>(),
                        incognitoTabModel,
                        expectedTabs);

        assertEquals(expectedTabs, shownTabs);
        verify(mTabListEditorCoordinator, never()).maybeShowSelectTabsIph();
        verify(mPageContentExtractionService, never()).getAllCachedTabIds(any());
        verify(mTabModelSelector, never()).getModel(false);
    }
}
