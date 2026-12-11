// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.incognito.reauth;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;

import androidx.activity.OnBackPressedCallback;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.hub.HubManager;
import org.chromium.chrome.browser.hub.PaneId;
import org.chromium.chrome.browser.hub.PaneManager;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab_ui.TabSwitcherCustomViewManager;
import org.chromium.chrome.browser.tab_ui.TabSwitcherUtils.HubShowReason;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHost;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostRegistry;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.Arrays;
import java.util.Collection;

/**
 * Robolectric tests for {@link IncognitoReauthCoordinatorFactory}.
 *
 * <p>TODO(crbug.com/40056462): Remove parameterization to improve readability of the tests.
 */
@RunWith(ParameterizedRobolectricTestRunner.class)
public class IncognitoReauthCoordinatorFactoryTest {
    public @Rule MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule(order = -2)
    public BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Mock private Context mContextMock;
    @Mock private TabModelSelector mTabModelSelectorMock;
    @Mock private ModalDialogManager mModalDialogManagerMock;
    @Mock private IncognitoReauthManager mIncognitoReauthManagerMock;
    @Mock private TabSwitcherCustomViewManager mTabSwitcherCustomViewManagerMock;
    @Mock private LayoutManager mLayoutManagerMock;
    @Mock private Intent mIntentMock;
    @Mock private TabModel mIncognitoTabModelMock;
    @Mock private TabRemover mTabRemoverMock;
    @Mock private IncognitoReauthManager.IncognitoReauthCallback mIncognitoReauthCallbackMock;
    @Mock private IncognitoReauthMenuDelegate mIncognitoReauthMenuDelegateMock;
    @Mock private IncognitoTabHost mIncognitoTabHostMock;
    @Mock private HubManager mHubManagerMock;
    @Mock private PaneManager mPaneManagerMock;
    @Mock private Profile mRegularProfileMock;
    @Mock private Profile mOtrProfileMock;

    private final OnBackPressedCallback mOnBackPressedCallbackMock =
            new OnBackPressedCallback(false) {
                @Override
                public void handleOnBackPressed() {}
            };

    private final boolean mIsTabbedActivity;

    private OneshotSupplierImpl<HubManager> mHubManagerSupplier = new OneshotSupplierImpl<>();
    private IncognitoReauthCoordinatorFactory mIncognitoReauthCoordinatorFactory;

    @ParameterizedRobolectricTestRunner.Parameters
    public static Collection testSuiteParameters() {
        return Arrays.asList(new Object[][] {{true}, {false}});
    }

    public IncognitoReauthCoordinatorFactoryTest(boolean isTabbedActivity) {
        mIsTabbedActivity = isTabbedActivity;
    }

    @Before
    public void setUp() {
        // Incognito opening as a window has its own test. Pin it off here so that the other tests
        // do not depend on the display size Robolectric emulates.
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);

        when(mHubManagerMock.getPaneManager()).thenReturn(mPaneManagerMock);
        mHubManagerSupplier.set(mHubManagerMock);

        mIncognitoReauthCoordinatorFactory =
                new IncognitoReauthCoordinatorFactory(
                        mContextMock,
                        mTabModelSelectorMock,
                        mModalDialogManagerMock,
                        mIncognitoReauthManagerMock,
                        mLayoutManagerMock,
                        mHubManagerSupplier,
                        mIntentMock,
                        mIsTabbedActivity);

        if (mIsTabbedActivity) {
            mIncognitoReauthCoordinatorFactory.setTabSwitcherCustomViewManager(
                    mTabSwitcherCustomViewManagerMock);
        }

        mIncognitoReauthCoordinatorFactory.mIncognitoReauthMenuDelegateForTesting =
                mIncognitoReauthMenuDelegateMock;
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
        IncognitoTabHostRegistry.getInstance().unregister(mIncognitoTabHostMock);

        verifyNoMoreInteractions(
                mContextMock,
                mTabModelSelectorMock,
                mIncognitoTabModelMock,
                mModalDialogManagerMock,
                mIncognitoReauthManagerMock,
                mTabSwitcherCustomViewManagerMock,
                mLayoutManagerMock,
                mPaneManagerMock,
                mIncognitoTabHostMock);
    }

    @Test
    public void testSeeOtherTabsRunnable_IsInvokedCorrectly_LayoutNotVisible() {
        Runnable seeOtherTabsRunnable =
                mIncognitoReauthCoordinatorFactory.getSeeOtherTabsRunnable();
        if (mIsTabbedActivity) {
            when(mLayoutManagerMock.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
            doNothing().when(mTabModelSelectorMock).selectModel(/* incognito= */ false);
            doNothing()
                    .when(mLayoutManagerMock)
                    .showLayout(eq(LayoutType.HUB), /* animate= */ eq(false));
            HistogramWatcher watcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            "Android.Hub.ShowReason", HubShowReason.INCOGNITO_REAUTH);

            seeOtherTabsRunnable.run();

            verify(mLayoutManagerMock, times(2)).isLayoutVisible(LayoutType.HUB);
            verify(mLayoutManagerMock).getNextLayoutType();
            verify(mTabModelSelectorMock, times(1)).selectModel(/* incognito= */ eq(false));
            verify(mLayoutManagerMock, times(1))
                    .showLayout(eq(LayoutType.HUB), /* animate= */ eq(false));
            watcher.assertExpected();
        } else {
            doNothing().when(mContextMock).startActivity(mIntentMock);
            seeOtherTabsRunnable.run();
            verify(mContextMock, times(1)).startActivity(mIntentMock);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.DISABLE_GRID_TAB_SWITCHER)
    public void
            testSeeOtherTabsRunnable_IsInvokedCorrectly_LayoutNotVisible_disabledOnDesktop_doesNotShowHub() {
        if (!mIsTabbedActivity) return;

        DeviceInfo.setIsDesktopForTesting(true);
        Runnable seeOtherTabsRunnable =
                mIncognitoReauthCoordinatorFactory.getSeeOtherTabsRunnable();
        when(mLayoutManagerMock.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        doNothing().when(mTabModelSelectorMock).selectModel(/* incognito= */ false);

        seeOtherTabsRunnable.run();

        verify(mLayoutManagerMock).isLayoutVisible(LayoutType.HUB);
        verify(mTabModelSelectorMock, times(1)).selectModel(/* incognito= */ eq(false));
        verify(mLayoutManagerMock, never()).showLayout(eq(LayoutType.HUB), anyBoolean());
    }

    @Test
    public void testSeeOtherTabsRunnable_EmptyRegularTabModel_DoesNotDoubleRecord() {
        if (!mIsTabbedActivity) return;

        Runnable seeOtherTabsRunnable =
                mIncognitoReauthCoordinatorFactory.getSeeOtherTabsRunnable();
        when(mLayoutManagerMock.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
        doAnswer(
                        invocation -> {
                            when(mLayoutManagerMock.getNextLayoutType()).thenReturn(LayoutType.HUB);
                            return null;
                        })
                .when(mTabModelSelectorMock)
                .selectModel(/* incognito= */ false);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords("Android.Hub.ShowReason").build();

        seeOtherTabsRunnable.run();

        verify(mLayoutManagerMock, times(2)).isLayoutVisible(LayoutType.HUB);
        verify(mLayoutManagerMock).getNextLayoutType();
        verify(mTabModelSelectorMock).selectModel(/* incognito= */ false);
        verify(mLayoutManagerMock).showLayout(eq(LayoutType.HUB), eq(false));
        watcher.assertExpected();
    }

    @Test
    public void testSeeOtherTabsRunnable_IsInvokedCorrectly_LayoutVisible() {
        Runnable seeOtherTabsRunnable =
                mIncognitoReauthCoordinatorFactory.getSeeOtherTabsRunnable();
        if (mIsTabbedActivity) {
            when(mLayoutManagerMock.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
            doNothing().when(mTabModelSelectorMock).selectModel(/* incognito= */ false);
            doNothing()
                    .when(mLayoutManagerMock)
                    .showLayout(eq(LayoutType.HUB), /* animate= */ eq(false));

            seeOtherTabsRunnable.run();

            verify(mLayoutManagerMock).isLayoutVisible(LayoutType.HUB);
            verify(mTabModelSelectorMock, times(1)).selectModel(/* incognito= */ eq(false));
            verify(mPaneManagerMock).getDefaultPaneId();
            verify(mPaneManagerMock).focusPane(PaneId.TAB_SWITCHER);
        } else {
            doNothing().when(mContextMock).startActivity(mIntentMock);
            seeOtherTabsRunnable.run();
            verify(mContextMock, times(1)).startActivity(mIntentMock);
        }
    }

    @Test
    public void testSeeOtherTabsRunnable_IsInvokedCorrectly_LayoutVisible_DelayedHubInit() {
        if (!mIsTabbedActivity) return;

        mHubManagerSupplier = new OneshotSupplierImpl<>();
        mIncognitoReauthCoordinatorFactory =
                new IncognitoReauthCoordinatorFactory(
                        mContextMock,
                        mTabModelSelectorMock,
                        mModalDialogManagerMock,
                        mIncognitoReauthManagerMock,
                        mLayoutManagerMock,
                        mHubManagerSupplier,
                        mIntentMock,
                        /* isTabbedActivity= */ true);
        Runnable seeOtherTabsRunnable =
                mIncognitoReauthCoordinatorFactory.getSeeOtherTabsRunnable();
        when(mLayoutManagerMock.isLayoutVisible(LayoutType.HUB)).thenReturn(true);

        doNothing().when(mTabModelSelectorMock).selectModel(/* incognito= */ false);
        doNothing()
                .when(mLayoutManagerMock)
                .showLayout(eq(LayoutType.HUB), /* animate= */ eq(false));

        seeOtherTabsRunnable.run();
        verify(mLayoutManagerMock).isLayoutVisible(LayoutType.HUB);
        verify(mTabModelSelectorMock, times(1)).selectModel(/* incognito= */ eq(false));
        verifyNoInteractions(mPaneManagerMock);

        mHubManagerSupplier.set(mHubManagerMock);
        ShadowLooper.idleMainLooper();
        verify(mPaneManagerMock).getDefaultPaneId();
        verify(mPaneManagerMock).focusPane(PaneId.TAB_SWITCHER);
    }

    @Test
    public void testCloseAllIncognitoTabsRunnable_IsInvokedCorrectly() {
        Runnable closeAllIncognitoTabsRunnable =
                mIncognitoReauthCoordinatorFactory.getCloseAllIncognitoTabsRunnable();
        IncognitoTabHostRegistry.getInstance().register(mIncognitoTabHostMock);

        when(mTabModelSelectorMock.getProfile(/* offTheRecord= */ true)).thenReturn(null);
        closeAllIncognitoTabsRunnable.run();
        verifyNoInteractions(mIncognitoTabHostMock);

        when(mOtrProfileMock.isOffTheRecord()).thenReturn(true);
        when(mOtrProfileMock.isPrimaryOtrProfile()).thenReturn(true);
        when(mOtrProfileMock.getOriginalProfile()).thenReturn(mRegularProfileMock);
        when(mOtrProfileMock.getOtrProfileId()).thenReturn(OtrProfileId.getPrimaryOtrProfileId());
        when(mTabModelSelectorMock.getProfile(/* offTheRecord= */ true))
                .thenReturn(mOtrProfileMock);
        closeAllIncognitoTabsRunnable.run();

        verify(mTabModelSelectorMock, times(2)).getProfile(/* offTheRecord= */ true);
        verify(mIncognitoTabHostMock, times(1))
                .closeAllIncognitoTabs(mRegularProfileMock, OtrProfileId.getPrimaryOtrProfileId());
    }

    @Test
    public void testCloseAllIncognitoTabsRunnable_NonPrimaryOtrCct_ClosesTabModel() {
        Runnable closeAllIncognitoTabsRunnable =
                mIncognitoReauthCoordinatorFactory.getCloseAllIncognitoTabsRunnable();
        IncognitoTabHostRegistry.getInstance().register(mIncognitoTabHostMock);

        OtrProfileId nonPrimaryOtrId = new OtrProfileId("CCT:Incognito:1");
        when(mOtrProfileMock.isOffTheRecord()).thenReturn(true);
        when(mOtrProfileMock.isPrimaryOtrProfile()).thenReturn(false);
        when(mOtrProfileMock.getOriginalProfile()).thenReturn(mRegularProfileMock);
        when(mOtrProfileMock.getOtrProfileId()).thenReturn(nonPrimaryOtrId);
        when(mTabModelSelectorMock.getProfile(/* offTheRecord= */ true))
                .thenReturn(mOtrProfileMock);
        if (!mIsTabbedActivity) {
            when(mTabModelSelectorMock.getModel(/* incognito= */ true))
                    .thenReturn(mIncognitoTabModelMock);
            when(mIncognitoTabModelMock.getTabRemover()).thenReturn(mTabRemoverMock);
        }

        closeAllIncognitoTabsRunnable.run();

        verify(mTabModelSelectorMock).getProfile(/* offTheRecord= */ true);
        verify(mIncognitoTabHostMock).closeAllIncognitoTabs(mRegularProfileMock, nonPrimaryOtrId);
        if (!mIsTabbedActivity) {
            verify(mTabModelSelectorMock).getModel(/* incognito= */ true);
            verify(mIncognitoTabModelMock).getTabRemover();
            verify(mTabRemoverMock)
                    .closeTabs(TabClosureParams.closeAllTabs().build(), /* allowDialog= */ false);
        }
    }

    @Test
    public void testBackPressRunnable_IsInvokedCorrectly_LayoutNotVisible() {
        Runnable backPressRunnable = mIncognitoReauthCoordinatorFactory.getBackPressRunnable();
        // Does the same thing as see other tabs runnable.
        if (mIsTabbedActivity) {
            when(mLayoutManagerMock.isLayoutVisible(LayoutType.HUB)).thenReturn(false);
            doNothing().when(mTabModelSelectorMock).selectModel(/* incognito= */ false);
            doNothing()
                    .when(mLayoutManagerMock)
                    .showLayout(eq(LayoutType.HUB), /* animate= */ eq(false));

            backPressRunnable.run();

            verify(mLayoutManagerMock, times(2)).isLayoutVisible(LayoutType.HUB);
            verify(mLayoutManagerMock).getNextLayoutType();
            verify(mTabModelSelectorMock, times(1)).selectModel(/* incognito= */ eq(false));
            verify(mLayoutManagerMock).showLayout(eq(LayoutType.HUB), /* animate= */ eq(false));
        } else {
            doNothing().when(mContextMock).startActivity(mIntentMock);
            backPressRunnable.run();
            verify(mContextMock, times(1)).startActivity(mIntentMock);
        }
    }

    @Test
    public void testBackPressRunnable_IsInvokedCorrectly_LayoutVisible() {
        Runnable backPressRunnable = mIncognitoReauthCoordinatorFactory.getBackPressRunnable();
        // Does the same thing as see other tabs runnable.
        if (mIsTabbedActivity) {
            when(mLayoutManagerMock.isLayoutVisible(LayoutType.HUB)).thenReturn(true);
            doNothing().when(mTabModelSelectorMock).selectModel(/* incognito= */ false);
            doNothing()
                    .when(mLayoutManagerMock)
                    .showLayout(eq(LayoutType.HUB), /* animate= */ eq(false));

            backPressRunnable.run();

            verify(mLayoutManagerMock).isLayoutVisible(LayoutType.HUB);
            verify(mTabModelSelectorMock, times(1)).selectModel(/* incognito= */ eq(false));
            verify(mPaneManagerMock).getDefaultPaneId();
            verify(mPaneManagerMock).focusPane(PaneId.TAB_SWITCHER);
        } else {
            doNothing().when(mContextMock).startActivity(mIntentMock);
            backPressRunnable.run();
            verify(mContextMock, times(1)).startActivity(mIntentMock);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBackPressRunnable_IncognitoAsWindow_MovesTaskToBack_ExceptForCct() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        if (mIsTabbedActivity) {
            Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
            mIncognitoReauthCoordinatorFactory =
                    new IncognitoReauthCoordinatorFactory(
                            activity,
                            mTabModelSelectorMock,
                            mModalDialogManagerMock,
                            mIncognitoReauthManagerMock,
                            mLayoutManagerMock,
                            mHubManagerSupplier,
                            mIntentMock,
                            /* isTabbedActivity= */ true);

            mIncognitoReauthCoordinatorFactory.getBackPressRunnable().run();

            // The regular model must not be selected in an Incognito window. tearDown() verifies
            // that the tab model selector and the layout manager were left untouched.
            assertTrue(Shadows.shadowOf(activity).isTaskMovedToBack());
        } else {
            doNothing().when(mContextMock).startActivity(mIntentMock);
            mIncognitoReauthCoordinatorFactory.getBackPressRunnable().run();
            verify(mContextMock, times(1)).startActivity(mIntentMock);
        }
    }

    @Test
    public void testCreateIncognitoReauthCoordinator_ForFullScreen_ReturnsFullScreenCoordinator() {
        IncognitoReauthCoordinator coordinator =
                mIncognitoReauthCoordinatorFactory.createIncognitoReauthCoordinator(
                        mIncognitoReauthCallbackMock,
                        /* showFullScreen= */ true,
                        mOnBackPressedCallbackMock);
        assertTrue(
                "Wrong coordinator instance created!",
                coordinator instanceof FullScreenIncognitoReauthCoordinator);
    }

    @Test
    public void
            testCreateIncognitoReauthCoordinator_ForTabSwitcher_ReturnsTabSwitcherCoordinator_ExceptForCct() {
        if (mIsTabbedActivity) {
            IncognitoReauthCoordinator coordinator =
                    mIncognitoReauthCoordinatorFactory.createIncognitoReauthCoordinator(
                            mIncognitoReauthCallbackMock,
                            /* showFullScreen= */ false,
                            mOnBackPressedCallbackMock);
            assertTrue(
                    "Wrong coordinator instance created!",
                    coordinator
                            .getClass()
                            .isAssignableFrom(TabSwitcherIncognitoReauthCoordinator.class));
        } else {
            IncognitoReauthCoordinator coordinator =
                    mIncognitoReauthCoordinatorFactory.createIncognitoReauthCoordinator(
                            mIncognitoReauthCallbackMock,
                            /* showFullScreen= */ true,
                            mOnBackPressedCallbackMock);
            assertTrue(
                    "Wrong coordinator instance created!",
                    coordinator
                            .getClass()
                            .isAssignableFrom(FullScreenIncognitoReauthCoordinator.class));
        }
    }

    @Test
    public void testAreDependenciesReadyFor() {
        if (mIsTabbedActivity) {
            // The TabSwitcherCustomViewManager is set.
            assertTrue(
                    mIncognitoReauthCoordinatorFactory.areDependenciesReadyFor(
                            /* showFullScreen= */ true));
            assertTrue(
                    mIncognitoReauthCoordinatorFactory.areDependenciesReadyFor(
                            /* showFullScreen= */ false));
        } else {
            // The TabSwitcherCustomViewManager is not set.
            assertTrue(
                    mIncognitoReauthCoordinatorFactory.areDependenciesReadyFor(
                            /* showFullScreen= */ true));
            assertFalse(
                    mIncognitoReauthCoordinatorFactory.areDependenciesReadyFor(
                            /* showFullScreen= */ false));
        }
    }
}
