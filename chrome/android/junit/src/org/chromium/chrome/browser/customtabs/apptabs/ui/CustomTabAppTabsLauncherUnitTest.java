// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModelOrchestrator;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishReason;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileResolver;
import org.chromium.chrome.browser.profiles.ProfileResolverJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorObserver;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.WindowAndroid.IntentCallback;

/** Unit tests for {@link CustomTabAppTabsLauncher}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabAppTabsLauncherUnitTest {
    private static final String CLIENT_PACKAGE = "com.example.client";
    private static final String ACCOUNT_ID = "account@example.com";
    private static final int CURRENT_TAB_ID = 42;
    private static final int PICKED_TAB_ID = 41;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowserServicesIntentDataProvider mIntentDataProvider;
    @Mock private CustomTabAppTabModelOrchestrator mOrchestrator;
    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Mock private TabModelSelectorImpl mTabModelSelector;
    @Mock private TabModel mRegularTabModel;
    @Mock private Profile mProfile;
    @Mock private ProfileResolver.Natives mProfileResolverNatives;
    @Mock private TabContentManager mTabContentManager;
    @Mock private CustomTabActivityNavigationController mNavigationController;
    @Mock private Tab mRealTab;
    @Mock private Tab mPlaceholderTab;

    @Captor private ArgumentCaptor<Intent> mIntentCaptor;
    @Captor private ArgumentCaptor<IntentCallback> mResultCallbackCaptor;
    @Captor private ArgumentCaptor<TabModelSelectorObserver> mSelectorObserverCaptor;

    private TestCustomTabActivity mActivity;
    private CustomTabAppTabsLauncher mLauncher;
    private boolean mIsInNightMode;

    private class TestCustomTabActivity extends CustomTabActivity {
        private boolean mTabModelsInitialized = true;
        private @Nullable Tab mActivityTab;
        private boolean mMovedTaskToBack;

        void setTabModelsInitialized(boolean initialized) {
            mTabModelsInitialized = initialized;
        }

        void setActivityTab(@Nullable Tab tab) {
            mActivityTab = tab;
        }

        void publishSelector(TabModelSelector selector) {
            ((SettableMonotonicObservableSupplier<TabModelSelector>) getTabModelSelectorSupplier())
                    .set(selector);
        }

        boolean wasMovedTaskToBack() {
            return mMovedTaskToBack;
        }

        @Override
        public String getPackageName() {
            return "org.chromium.chrome";
        }

        @Override
        public boolean isFinishing() {
            return false;
        }

        @Override
        public boolean isDestroyed() {
            return false;
        }

        @Override
        public boolean moveTaskToBack(boolean nonRoot) {
            mMovedTaskToBack = true;
            return true;
        }

        @Override
        public ActivityWindowAndroid getWindowAndroid() {
            return mWindowAndroid;
        }

        @Override
        public boolean areTabModelsInitialized() {
            return mTabModelsInitialized;
        }

        @Override
        public TabModelSelectorImpl getTabModelSelector() {
            return mTabModelSelector;
        }

        @Override
        public @Nullable Tab getActivityTab() {
            return mActivityTab;
        }

        @Override
        public TabContentManager getTabContentManager() {
            return mTabContentManager;
        }

        @Override
        public CustomTabActivityNavigationController getCustomTabActivityNavigationController() {
            return mNavigationController;
        }
    }

    @Before
    public void setUp() {
        ProfileResolverJni.setInstanceForTesting(mProfileResolverNatives);
        when(mProfileResolverNatives.tokenizeProfileToBytes(mProfile))
                .thenReturn(new byte[] {1, 2, 3});

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mTabModelSelector.getCurrentTabModelSupplier())
                .thenReturn(ObservableSuppliers.alwaysNull());
        when(mTabModelSelector.getModel(false)).thenReturn(mRegularTabModel);
        when(mRegularTabModel.getProfile()).thenReturn(mProfile);
        when(mOrchestrator.getClientPackageName()).thenReturn(CLIENT_PACKAGE);
        when(mOrchestrator.getAccountId()).thenReturn(ACCOUNT_ID);
        when(mWindowAndroid.showIntent(any(Intent.class), any(IntentCallback.class), isNull()))
                .thenReturn(true);

        when(mRealTab.getId()).thenReturn(CURRENT_TAB_ID);
        when(mRealTab.getUserDataHost()).thenReturn(new UserDataHost());
        when(mPlaceholderTab.getId()).thenReturn(100);
        when(mPlaceholderTab.getUserDataHost()).thenReturn(new UserDataHost());
        AppTabsPlaceholder.mark(mPlaceholderTab);

        mActivity = new TestCustomTabActivity();
        mActivity.setActivityTab(mPlaceholderTab);
        mActivity.publishSelector(mTabModelSelector);
        clearInvocations(mTabModelSelector);
        mLauncher = createLauncher(mActivity);
    }

    private CustomTabAppTabsLauncher createLauncher(TestCustomTabActivity activity) {
        return new CustomTabAppTabsLauncher(
                activity, mIntentDataProvider, () -> mOrchestrator, () -> mIsInNightMode);
    }

    @Test
    public void switcherOnlyLaunch_opensSwitcherWithNoActiveTabAndNoAnimation() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        mLauncher.maybeOpenOnLaunch();

        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());
        Intent launched = mIntentCaptor.getValue();
        assertEquals(
                Tab.INVALID_TAB_ID,
                launched.getIntExtra(
                        CustomTabAppTabsActivity.EXTRA_CURRENT_TAB_ID, CURRENT_TAB_ID));
        assertTrue((launched.getFlags() & Intent.FLAG_ACTIVITY_NO_ANIMATION) != 0);
        verify(mTabContentManager, never()).cacheTabThumbnail(any(), anyBoolean());
    }

    @Test
    public void switcherOnlyLaunch_waitsForTabStateInitBeforeOpening() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);

        mLauncher.maybeOpenOnLaunch();

        verify(mWindowAndroid, never()).showIntent(any(Intent.class), any(), any());
        verify(mTabModelSelector).addObserver(mSelectorObserverCaptor.capture());

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        mSelectorObserverCaptor.getValue().onTabStateInitialized();

        verify(mWindowAndroid).showIntent(any(Intent.class), any(), isNull());
    }

    @Test
    public void switcherOnlyLaunch_waitsForTabModelsInitBeforeOpening() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        TestCustomTabActivity uninitializedActivity = new TestCustomTabActivity();
        uninitializedActivity.setTabModelsInitialized(false);
        uninitializedActivity.setActivityTab(mPlaceholderTab);
        CustomTabAppTabsLauncher launcher = createLauncher(uninitializedActivity);

        launcher.maybeOpenOnLaunch();

        verify(mWindowAndroid, never()).showIntent(any(Intent.class), any(), any());

        uninitializedActivity.setTabModelsInitialized(true);
        uninitializedActivity.publishSelector(mTabModelSelector);

        verify(mWindowAndroid).showIntent(any(Intent.class), any(), isNull());
    }

    @Test
    public void switcherOnlyLaunch_launchFails_finishesPlaceholderWithOther() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        when(mWindowAndroid.showIntent(any(Intent.class), any(IntentCallback.class), isNull()))
                .thenReturn(false);

        mLauncher.maybeOpenOnLaunch();

        verify(mNavigationController).finish(FinishReason.OTHER);
    }

    @Test
    public void recreation_doesNotLaunchSecondSwitcher() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        mLauncher.maybeOpenOnLaunch();
        verify(mWindowAndroid, times(1)).showIntent(any(Intent.class), any(), isNull());

        Bundle savedState = new Bundle();
        mLauncher.onSaveInstanceState(savedState);
        assertTrue(savedState.getBoolean(CustomTabAppTabsLauncher.KEY_SWITCHER_LAUNCHED));

        CustomTabAppTabsLauncher recreated = createLauncher(mActivity);
        recreated.restoreInstanceState(savedState);
        recreated.maybeOpenOnLaunch();

        verify(mWindowAndroid, times(1)).showIntent(any(Intent.class), any(), isNull());
    }

    @Test
    public void recreatedAfterSwitcherLaunch_finishesPlaceholderOnResume() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        Bundle savedState = new Bundle();
        savedState.putBoolean(CustomTabAppTabsLauncher.KEY_SWITCHER_LAUNCHED, true);
        mLauncher.restoreInstanceState(savedState);

        // The switcher closed while the activity was recreated, so its result was dropped.
        mLauncher.maybeOpenOnLaunch();
        mLauncher.onResumeWithNative();

        verify(mWindowAndroid, never()).showIntent(any(Intent.class), any(), any());
        verify(mNavigationController).finish(FinishReason.OTHER);
    }

    @Test
    public void resumeBeforeSwitcherLaunch_doesNotFinish() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        mLauncher.onResumeWithNative();

        verify(mNavigationController, never()).finish(anyInt());
    }

    @Test
    public void resumeWhileSwitcherOpenOrAfterPick_doesNotFinish() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        when(mOrchestrator.switchToTab(mActivity, PICKED_TAB_ID)).thenReturn(true);
        mLauncher.maybeOpenOnLaunch();
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());

        // At startup, the activity can resume right after the switcher was opened.
        mLauncher.onResumeWithNative();
        verify(mNavigationController, never()).finish(anyInt());

        // The picked tab replaces the placeholder before the activity resumes.
        Intent result =
                new Intent()
                        .putExtra(CustomTabAppTabsActivity.EXTRA_SELECTED_TAB_ID, PICKED_TAB_ID);
        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_OK, result);
        mActivity.setActivityTab(mRealTab);
        mLauncher.onResumeWithNative();

        verify(mNavigationController, never()).finish(anyInt());
    }

    @Test
    public void resultOk_switchesToPickedTabAndDoesNotFinish() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        when(mOrchestrator.switchToTab(mActivity, PICKED_TAB_ID)).thenReturn(true);

        mLauncher.maybeOpenOnLaunch();
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());

        Intent result =
                new Intent()
                        .putExtra(CustomTabAppTabsActivity.EXTRA_SELECTED_TAB_ID, PICKED_TAB_ID);
        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_OK, result);

        verify(mOrchestrator).switchToTab(mActivity, PICKED_TAB_ID);
        verify(mOrchestrator, never()).clearPersistedTabsCache();
        verify(mNavigationController, never()).finish(anyInt());
        assertFalse(mActivity.wasMovedTaskToBack());
    }

    @Test
    public void resultCanceled_withPlaceholder_finishesWithUserNavigationAndClearsCache() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        mLauncher.maybeOpenOnLaunch();
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());

        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);

        verify(mOrchestrator).clearPersistedTabsCache();
        verify(mNavigationController).finish(FinishReason.USER_NAVIGATION);
        assertFalse(mActivity.wasMovedTaskToBack());
    }

    @Test
    public void resultOk_switchFailedWithPlaceholder_finishesWithOtherAndClearsCache() {
        when(mIntentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        when(mOrchestrator.switchToTab(mActivity, PICKED_TAB_ID)).thenReturn(false);

        mLauncher.maybeOpenOnLaunch();
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());

        Intent result =
                new Intent()
                        .putExtra(CustomTabAppTabsActivity.EXTRA_SELECTED_TAB_ID, PICKED_TAB_ID);
        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_OK, result);

        verify(mOrchestrator).clearPersistedTabsCache();
        verify(mNavigationController).finish(FinishReason.OTHER);
    }

    @Test
    public void embedderLaunchOnRealTab_cachesThumbnailAndFinishesOnCancel() {
        mActivity.setActivityTab(mRealTab);

        mLauncher.openTabSwitcherForEmbedder(/* moveTaskToBackOnCancel= */ false);

        verify(mTabContentManager).cacheTabThumbnail(mRealTab, false);
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());
        Intent launched = mIntentCaptor.getValue();
        assertEquals(
                Tab.INVALID_TAB_ID,
                launched.getIntExtra(
                        CustomTabAppTabsActivity.EXTRA_CURRENT_TAB_ID, CURRENT_TAB_ID));
        assertTrue((launched.getFlags() & Intent.FLAG_ACTIVITY_NO_ANIMATION) != 0);

        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);

        verify(mOrchestrator).clearPersistedTabsCache();
        verify(mNavigationController).finish(FinishReason.USER_NAVIGATION);
        assertFalse(mActivity.wasMovedTaskToBack());
    }

    @Test
    public void embedderLaunchOnRealTab_crossTaskReuse_movesTaskToBackOnCancel() {
        mActivity.setActivityTab(mRealTab);

        mLauncher.openTabSwitcherForEmbedder(/* moveTaskToBackOnCancel= */ true);

        verify(mTabContentManager).cacheTabThumbnail(mRealTab, false);
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());
        Intent launched = mIntentCaptor.getValue();
        assertEquals(
                Tab.INVALID_TAB_ID,
                launched.getIntExtra(
                        CustomTabAppTabsActivity.EXTRA_CURRENT_TAB_ID, CURRENT_TAB_ID));
        assertTrue((launched.getFlags() & Intent.FLAG_ACTIVITY_NO_ANIMATION) != 0);

        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);

        verify(mOrchestrator).clearPersistedTabsCache();
        verify(mNavigationController, never()).finish(anyInt());
        assertTrue(mActivity.wasMovedTaskToBack());
    }

    @Test
    public void toolbarLaunchOnRealTab_highlightsCurrentTabAndStaysOnCancel() {
        mActivity.setActivityTab(mRealTab);

        mLauncher.openTabSwitcher(/* launchedFromEmbedder= */ false);

        verify(mTabContentManager).cacheTabThumbnail(mRealTab, false);
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());
        Intent launched = mIntentCaptor.getValue();
        assertEquals(
                CURRENT_TAB_ID,
                launched.getIntExtra(
                        CustomTabAppTabsActivity.EXTRA_CURRENT_TAB_ID, Tab.INVALID_TAB_ID));
        assertFalse((launched.getFlags() & Intent.FLAG_ACTIVITY_NO_ANIMATION) != 0);

        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);

        verify(mOrchestrator).clearPersistedTabsCache();
        verify(mNavigationController, never()).finish(anyInt());
        assertFalse(mActivity.wasMovedTaskToBack());
    }

    @Test
    public void embedderLaunchWhileToolbarSwitcherOpen_sameTask_finishesOnCancel() {
        mActivity.setActivityTab(mRealTab);
        mLauncher.openTabSwitcher(/* launchedFromEmbedder= */ false);
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());

        // The client app asks for the switcher while it is already open from the toolbar.
        mLauncher.openTabSwitcherForEmbedder(/* moveTaskToBackOnCancel= */ false);
        // No second switcher is launched.
        verify(mWindowAndroid, times(1))
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());

        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);

        verify(mNavigationController).finish(FinishReason.USER_NAVIGATION);
        assertFalse(mActivity.wasMovedTaskToBack());
    }

    @Test
    public void embedderLaunchWhileToolbarSwitcherOpen_crossTaskReuse_movesTaskToBackOnCancel() {
        mActivity.setActivityTab(mRealTab);
        mLauncher.openTabSwitcher(/* launchedFromEmbedder= */ false);
        verify(mWindowAndroid)
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());

        // The client app asks for the switcher from another task while it is already open.
        mLauncher.openTabSwitcherForEmbedder(/* moveTaskToBackOnCancel= */ true);
        // No second switcher is launched.
        verify(mWindowAndroid, times(1))
                .showIntent(mIntentCaptor.capture(), mResultCallbackCaptor.capture(), isNull());

        mResultCallbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);

        verify(mNavigationController, never()).finish(anyInt());
        assertTrue(mActivity.wasMovedTaskToBack());
    }
}
