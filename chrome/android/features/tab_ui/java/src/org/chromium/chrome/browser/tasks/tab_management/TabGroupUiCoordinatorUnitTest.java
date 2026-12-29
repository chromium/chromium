// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.CallbackUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.actor.ui.ActorUiTabController;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingServiceFactory;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.layouts.LayoutStateProvider;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoBarThrottle;
import org.chromium.chrome.browser.tabmodel.TabCreatorManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.toolbar.bottom.BottomControlsCoordinator.BottomControlsVisibilityController;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.data_sharing.DataSharingService;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.List;
import java.util.function.Supplier;

/** Unit tests for {@link TabGroupUiCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.DATA_SHARING)
public class TabGroupUiCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private ScrimManager mScrimManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabContentManager mTabContentManager;
    @Mock private TabCreatorManager mTabCreatorManager;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private ThemeColorProvider mThemeColorProvider;
    @Mock private UndoBarThrottle mUndoBarThrottle;
    @Mock private Supplier<ShareDelegate> mShareDelegateSupplier;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Profile mProfile;
    @Mock private Profile mSelectorProfile;
    @Mock private FaviconHelper.Natives mFaviconHelperJniMock;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private DataSharingService mDataSharingService;
    @Mock private CollaborationService mCollaborationService;
    @Mock private ServiceStatus mServiceStatus;
    @Mock private BottomControlsVisibilityController mVisibilityController;

    private Activity mActivity;

    private final MonotonicObservableSupplier<TabBookmarker> mTabBookmarkerSupplier =
            ObservableSuppliers.alwaysNull();
    private final SettableNonNullObservableSupplier<Boolean> mOmniboxFocusStateSupplier =
            ObservableSuppliers.createNonNull(false);
    private final OneshotSupplierImpl<LayoutStateProvider> mLayoutStateProviderSupplier =
            new OneshotSupplierImpl<>();

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
    }

    private TabGroupUiCoordinator createAndInitializeCoordinator() {
        when(mFaviconHelperJniMock.init()).thenReturn(1L);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJniMock);
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mSelectorProfile))
                .thenReturn(false);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        DataSharingServiceFactory.setForTesting(mDataSharingService);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(false);
        ActorUiTabController.setActorUiSupportedForTesting(false);

        MockTabModel tabModel = new MockTabModel(mProfile, /* delegate= */ null);
        MockTabModel incognitoTabModel = new MockTabModel(mProfile, /* delegate= */ null);
        SettableMonotonicObservableSupplier<TabModel> tabModelSupplier =
                ObservableSuppliers.createMonotonic();
        tabModelSupplier.set(tabModel);
        when(mTabModelSelector.getModel(/* incognito= */ false)).thenReturn(tabModel);
        when(mTabModelSelector.getProfile(/* offTheRecord= */ false)).thenReturn(mSelectorProfile);
        when(mTabModelSelector.getModel(/* incognito= */ true)).thenReturn(incognitoTabModel);
        when(mTabModelSelector.getModels()).thenReturn(List.of(tabModel, incognitoTabModel));
        when(mTabModelSelector.getCurrentTabModelSupplier()).thenReturn(tabModelSupplier);
        when(mThemeColorProvider.getTint()).thenReturn(ColorStateList.valueOf(Color.BLACK));

        TabGroupUiCoordinator coordinator =
                new TabGroupUiCoordinator(
                        mActivity,
                        mWindowAndroid,
                        new FrameLayout(mActivity),
                        mBrowserControlsStateProvider,
                        mScrimManager,
                        mOmniboxFocusStateSupplier,
                        mBottomSheetController,
                        mDataSharingTabManager,
                        mTabModelSelector,
                        mTabContentManager,
                        mTabCreatorManager,
                        mLayoutStateProviderSupplier,
                        mModalDialogManager,
                        mThemeColorProvider,
                        mUndoBarThrottle,
                        mTabBookmarkerSupplier,
                        mShareDelegateSupplier);
        coordinator.initializeWithNative(mVisibilityController, CallbackUtils.emptyCallback());
        return coordinator;
    }

    @Test
    public void testDestroy() {
        ViewGroup parentView = new FrameLayout(mActivity);
        TabGroupUiCoordinator coordinator =
                new TabGroupUiCoordinator(
                        mActivity,
                        mWindowAndroid,
                        parentView,
                        mBrowserControlsStateProvider,
                        mScrimManager,
                        mOmniboxFocusStateSupplier,
                        mBottomSheetController,
                        mDataSharingTabManager,
                        mTabModelSelector,
                        mTabContentManager,
                        mTabCreatorManager,
                        mLayoutStateProviderSupplier,
                        mModalDialogManager,
                        mThemeColorProvider,
                        mUndoBarThrottle,
                        mTabBookmarkerSupplier,
                        mShareDelegateSupplier);
        coordinator.destroy();
        // When called before #initializeWithNative, it should not result in a crash.
    }

    @Test
    public void testInitializeWithNative_ReadsRegularProfileFromSelector() {
        TabGroupUiCoordinator coordinator = createAndInitializeCoordinator();

        // Read once by the coordinator and once by the mediator it creates.
        verify(mTabModelSelector, times(2)).getProfile(/* offTheRecord= */ false);
        verify(mTabGroupSyncFeaturesJniMock).isTabGroupSyncEnabled(mSelectorProfile);
        coordinator.destroy();
    }
}
