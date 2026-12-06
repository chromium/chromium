// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Build;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.stubbing.Answer;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.back_press.MinimizeAppAndCloseTabBackPressHandler;
import org.chromium.chrome.browser.back_press.MinimizeAppAndCloseTabBackPressHandler.MinimizeAppAndCloseTabType;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishHandler;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishReason;
import org.chromium.chrome.browser.externalnav.ExternalNavigationDelegateImpl;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.util.List;

/**
 * Unit tests for {@link CustomTabActivityNavigationController}.
 *
 * <p>{@link CustomTabActivityNavigationController#navigate} is tested in integration with other
 * classes in {@link CustomTabActivityUrlLoadingTest}.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabActivityNavigationControllerTest {
    // onNewIntent() otherwise runs startup / native initialization logic.
    private static class TestChromeTabbedActivity extends ChromeTabbedActivity {
        private Intent mLastNewIntent;

        @Override
        @SuppressWarnings("MissingSuperCall")
        public void onNewIntent(Intent newIntent, Intent oldIntent) {
            mLastNewIntent = newIntent;
        }
    }

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final CustomTabActivityContentTestEnvironment env =
            new CustomTabActivityContentTestEnvironment();

    private CustomTabActivityNavigationController mNavigationController;

    @Mock CustomTabActivityTabController mTabController;
    @Mock FinishHandler mFinishHandler;

    @Before
    public void setUp() {
        // The "open in browser" flow checks PackageManagerUtils.canResolveActivity() for the
        // outgoing VIEW intent, and shows an error toast if nothing handles it. Register a
        // handler with Robolectric's PackageManager shadow so the intent resolves the way it
        // would on a real device.
        ResolveInfo browserResolveInfo = new ResolveInfo();
        browserResolveInfo.activityInfo = new ActivityInfo();
        browserResolveInfo.activityInfo.packageName = "com.test.browser";
        browserResolveInfo.activityInfo.name = "BrowserActivity";
        Intent browserIntent =
                new Intent(
                                Intent.ACTION_VIEW,
                                Uri.parse(CustomTabActivityContentTestEnvironment.INITIAL_URL))
                        .addCategory(Intent.CATEGORY_BROWSABLE);
        Shadows.shadowOf(ContextUtils.getApplicationContext().getPackageManager())
                .addResolveInfoForIntent(browserIntent, browserResolveInfo);

        mNavigationController = env.createNavigationController(mTabController);
        mNavigationController.setFinishHandler(mFinishHandler);
        Tab tab = env.prepareTab();
        when(tab.getUrl()).thenReturn(new GURL("")); // avoid WebDistillerUrlUtils going to native.
        env.tabProvider.setInitialTab(tab, TabCreationMode.DEFAULT);
    }

    // Predictive back is enabled by default on SDK 36+. Pin to older SDKs to
    // test the legacy back navigation path.
    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void finishes_IfBackNavigationClosesTheOnlyTabWithNoUnloadEvents() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler.getHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.MINIMIZE_APP)
                        .expectNoRecords(BackPressManager.getHistogramForTesting())
                        .expectNoRecords(
                                MinimizeAppAndCloseTabBackPressHandler
                                        .getCustomTabSeparateTaskHistogramNameForTesting())
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler
                                        .getCustomTabSameTaskHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.MINIMIZE_APP)
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler.getHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.MINIMIZE_APP_AND_CLOSE_TAB)
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler
                                        .getCustomTabSameTaskHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.MINIMIZE_APP_AND_CLOSE_TAB)
                        .expectIntRecord(
                                CustomTabActivityNavigationController.HISTOGRAM_FINISH_REASON,
                                FinishReason.USER_NAVIGATION)
                        .build();
        when(mTabController.onlyOneTabRemaining()).thenReturn(true);
        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(false);
        mNavigationController
                .getTabObserverForTesting()
                .onInitialTabCreated(env.prepareTab(), TabCreationMode.DEFAULT);
        assertTrue(mNavigationController.getHandleBackPressChangedSupplier().get());

        mNavigationController.navigateOnBack(FinishReason.USER_NAVIGATION);
        histogramWatcher.assertExpected();
        verify(mFinishHandler).onFinish(FinishReason.USER_NAVIGATION, true);
        env.tabProvider.removeTab();
        assertNull(env.tabProvider.getTab());
    }

    // Predictive back is enabled by default on SDK 36+. Pin to older SDKs to
    // test the legacy back navigation path.
    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void finishes_IfBackNavigationClosesTheOnlyTabWithUnloadHandler_CctBeforeUnload() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler.getHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.MINIMIZE_APP)
                        .expectNoRecords(BackPressManager.getHistogramForTesting())
                        .expectNoRecords(
                                MinimizeAppAndCloseTabBackPressHandler
                                        .getCustomTabSeparateTaskHistogramNameForTesting())
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler
                                        .getCustomTabSameTaskHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.MINIMIZE_APP)
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler.getHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.MINIMIZE_APP_AND_CLOSE_TAB)
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler
                                        .getCustomTabSameTaskHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.MINIMIZE_APP_AND_CLOSE_TAB)
                        .expectIntRecord(
                                CustomTabActivityNavigationController.HISTOGRAM_FINISH_REASON,
                                FinishReason.USER_NAVIGATION)
                        .build();
        when(mTabController.onlyOneTabRemaining()).thenReturn(true);
        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(true);
        mNavigationController
                .getTabObserverForTesting()
                .onInitialTabCreated(env.prepareTab(), TabCreationMode.DEFAULT);
        assertTrue(mNavigationController.getHandleBackPressChangedSupplier().get());

        mNavigationController.navigateOnBack(FinishReason.USER_NAVIGATION);
        histogramWatcher.assertExpected();
        verify(mFinishHandler).onFinish(FinishReason.USER_NAVIGATION, true);
        env.tabProvider.removeTab();
        assertNull(env.tabProvider.getTab());
    }

    // Predictive back is enabled by default on SDK 36+. Pin to older SDKs to
    // test the legacy back navigation path.
    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void doesntFinish_IfBackNavigationReplacesTabWithPreviousOne() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler.getHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.CLOSE_TAB)
                        .expectNoRecords(BackPressManager.getHistogramForTesting())
                        .build();
        doAnswer(
                        (Answer<Void>)
                                invocation -> {
                                    env.tabProvider.swapTab(env.prepareTab());
                                    return null;
                                })
                .when(mTabController)
                .closeTab();
        assertTrue(mNavigationController.getHandleBackPressChangedSupplier().get());

        mNavigationController.navigateOnBack(FinishReason.USER_NAVIGATION);
        histogramWatcher.assertExpected();
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void doesntFinish_IfBackNavigationHappensWithBeforeUnloadHandler() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                MinimizeAppAndCloseTabBackPressHandler.getHistogramNameForTesting(),
                                MinimizeAppAndCloseTabType.CLOSE_TAB)
                        .expectNoRecords(BackPressManager.getHistogramForTesting())
                        .build();

        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(true);

        mNavigationController.navigateOnBack(FinishReason.USER_NAVIGATION);
        histogramWatcher.assertExpected();
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void startsReparenting_WhenOpenInBrowserCalled_AndChromeCanHandleIntent() {
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        mNavigationController.openCurrentUrlInBrowser();
        assertNull(Shadows.shadowOf(env.activity).getNextStartedActivity());
        ArgumentCaptor<Intent> intentCaptor = ArgumentCaptor.forClass(Intent.class);
        verify(mTabController).detachAndStartReparenting(intentCaptor.capture(), any(), any());
        Intent intent = intentCaptor.getValue();
        assertTrue(intent.hasCategory(Intent.CATEGORY_BROWSABLE));
    }

    @Test
    public void finishes_whenDoneReparenting() {
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        ArgumentCaptor<Runnable> captor = ArgumentCaptor.forClass(Runnable.class);
        doNothing().when(mTabController).detachAndStartReparenting(any(), any(), captor.capture());

        mNavigationController.openCurrentUrlInBrowser();

        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
        captor.getValue().run();
        verify(mFinishHandler).onFinish(FinishReason.REPARENTING, false);
    }

    @Test
    public void finishes_whenDoneReparentingToAdjacentActivity() {
        TestChromeTabbedActivity adjacentActivity =
                Robolectric.buildActivity(TestChromeTabbedActivity.class).get();
        adjacentActivity.setInitializedForTesting(true);
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        MultiWindowUtils.setActivitySupplierForTesting(() -> adjacentActivity);
        TabWindowManager tabWindowManager = mock(TabWindowManager.class);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(tabWindowManager);
        when(tabWindowManager.getIdForWindow(adjacentActivity)).thenReturn(1);
        MultiWindowUtils.setActivityByWindowIdForTesting(1, adjacentActivity);

        mNavigationController.openCurrentUrlInBrowser();

        assertNotNull(adjacentActivity.mLastNewIntent);
        verify(mFinishHandler).onFinish(FinishReason.REPARENTING, false);
    }

    @Test
    public void startsNewActivity_WhenOpenInBrowserCalled_AndChromeCanNotHandleIntent() {
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> false);
        mNavigationController.openCurrentUrlInBrowser();
        verify(mTabController, never()).detachAndStartReparenting(any(), any(), any());
        Intent intent = Shadows.shadowOf(env.activity).getNextStartedActivity();
        assertNotNull(intent);
        assertTrue(intent.hasCategory(Intent.CATEGORY_BROWSABLE));
        verify(mFinishHandler).onFinish(FinishReason.OPEN_IN_BROWSER, true);
    }

    @Test
    public void startsNewActivity_WhenOpenInBrowserCalled_AndChromeCanHandleIntent_AndIsTwa() {
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        when(env.intentDataProvider.getActivityType())
                .thenReturn(ActivityType.TRUSTED_WEB_ACTIVITY);

        mNavigationController.openCurrentUrlInBrowser();
        verify(mTabController, never()).detachAndStartReparenting(any(), any(), any());
        assertNotNull(Shadows.shadowOf(env.activity).getNextStartedActivity());
        // The TWA client app must be kept alive, so the activity must not be finished.
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void doesNotFinish_WhenOpenInBrowserCalled_AndIsWebapp() {
        // Regression test for crbug.com/41495930 / crbug.com/510460240: "Open in
        // browser" from an installed webapp must open the URL in the browser without
        // finishing (and thus closing) the webapp.
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.WEBAPP);

        mNavigationController.openCurrentUrlInBrowser();

        verify(mTabController, never()).detachAndStartReparenting(any(), any(), any());
        assertNotNull(Shadows.shadowOf(env.activity).getNextStartedActivity());
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void doesNotFinish_WhenOpenInBrowserCalled_AndIsWebApk() {
        // Regression test for crbug.com/41495930: "Open in browser" from a WebAPK must
        // open the URL in the browser without finishing (and thus crashing) the WebAPK.
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.WEB_APK);

        mNavigationController.openCurrentUrlInBrowser();

        verify(mTabController, never()).detachAndStartReparenting(any(), any(), any());
        assertNotNull(Shadows.shadowOf(env.activity).getNextStartedActivity());
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void reparentsWithoutFinishing_WhenOpenInBrowserCalled_AndIsWebappWithChildTab() {
        // Follow-up for crbug.com/41495930: when the in-app browser of an installed
        // webapp shows a child tab (target="_blank"), "Open in browser" should move
        // the actual tab to the browser (preserving its state) and return the webapp
        // to its own tab, without finishing the activity.
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.WEBAPP);
        when(mTabController.getTabCount()).thenReturn(2);
        ArgumentCaptor<Runnable> callbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        doNothing()
                .when(mTabController)
                .detachAndStartReparenting(any(), any(), callbackCaptor.capture());

        mNavigationController.openCurrentUrlInBrowser();

        assertNull(Shadows.shadowOf(env.activity).getNextStartedActivity());
        verify(mTabController).detachAndStartReparenting(any(), any(), any());
        // The webapp must stay alive, even once reparenting completes.
        callbackCaptor.getValue().run();
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void reparentsWithoutFinishing_WhenOpenInBrowserCalled_AndIsWebApkWithChildTab() {
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.WEB_APK);
        when(mTabController.getTabCount()).thenReturn(2);
        ArgumentCaptor<Runnable> callbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        doNothing()
                .when(mTabController)
                .detachAndStartReparenting(any(), any(), callbackCaptor.capture());

        mNavigationController.openCurrentUrlInBrowser();

        assertNull(Shadows.shadowOf(env.activity).getNextStartedActivity());
        verify(mTabController).detachAndStartReparenting(any(), any(), any());
        callbackCaptor.getValue().run();
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void reparentsWithoutFinishing_WhenOpenInBrowserCalled_AndIsTwaWithChildTab() {
        ExternalNavigationDelegateImpl.setWillChromeHandleIntentHookForTesting(intent -> true);
        when(env.intentDataProvider.getActivityType())
                .thenReturn(ActivityType.TRUSTED_WEB_ACTIVITY);
        when(mTabController.getTabCount()).thenReturn(2);
        ArgumentCaptor<Runnable> callbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        doNothing()
                .when(mTabController)
                .detachAndStartReparenting(any(), any(), callbackCaptor.capture());

        mNavigationController.openCurrentUrlInBrowser();

        assertNull(Shadows.shadowOf(env.activity).getNextStartedActivity());
        verify(mTabController).detachAndStartReparenting(any(), any(), any());
        callbackCaptor.getValue().run();
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void observerDefaultsToOS_WhenOnlyOneTabRemains() {
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();
        when(mTabController.onlyOneTabRemaining()).thenReturn(false);
        when(mTabController.getTabCount()).thenReturn(2);
        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(false);
        mNavigationController.getTabObserverForTesting().onTabSwapped(env.prepareTab());
        // With multiple tabs, predictive back enabled, and initial tab mode set (default),
        // Chrome should handle the back press.
        mNavigationController.getTabObserverForTesting().onTabSwapped(env.prepareTab());
        assertTrue(
                "Chrome should handle back press when multiple tabs are present.",
                mNavigationController.getHandleBackPressChangedSupplier().get());

        // Now, simulate only one tab remaining.
        mNavigationController.navigateOnBack(FinishReason.HANDLED_BY_OS);
        when(mTabController.onlyOneTabRemaining()).thenReturn(true);
        // When only one tab remains, and predictive back conditions are met,
        // the OS should handle the back press (supplier should be false).
        mNavigationController.getTabObserverForTesting().onTabSwapped(env.prepareTab());
        assertFalse(
                "OS should handle back press when only one tab remains.",
                mNavigationController.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void observerDefaultsToOS_WhenInitialTabCountNotReflected() {
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();
        when(mTabController.onlyOneTabRemaining()).thenReturn(false);
        when(mTabController.getTabCount()).thenReturn(0);
        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(false);
        mNavigationController.getTabObserverForTesting().onTabSwapped(env.prepareTab());
        assertFalse(mNavigationController.getHandleBackPressChangedSupplier().get());

        mNavigationController.navigateOnBack(FinishReason.HANDLED_BY_OS);
        when(mTabController.onlyOneTabRemaining()).thenReturn(true);
        mNavigationController
                .getTabObserverForTesting()
                .onInitialTabCreated(env.prepareTab(), TabCreationMode.EARLY);
        assertFalse(mNavigationController.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void finishes_WhenOnAllTabsClosed() {
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();
        when(mTabController.onlyOneTabRemaining()).thenReturn(true);
        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(false);
        mNavigationController.getTabObserverForTesting().onTabSwapped(env.prepareTab());
        assertFalse(mNavigationController.getHandleBackPressChangedSupplier().get());

        mNavigationController.getTabObserverForTesting().onAllTabsClosed();
        assertFalse(mNavigationController.getHandleBackPressChangedSupplier().get());
        verify(mFinishHandler).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void observerDoesNotDefaultToOS_WhenPartialCCT() {
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();
        when(mTabController.onlyOneTabRemaining()).thenReturn(true);
        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(false);
        when(mNavigationController.getIntentDataProviderForTesting().isPartialCustomTab())
                .thenReturn(true);
        mNavigationController
                .getTabObserverForTesting()
                .onInitialTabCreated(env.prepareTab(), TabCreationMode.DEFAULT);
        assertTrue(mNavigationController.getHandleBackPressChangedSupplier().get());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void predictiveBackGesture_RequiresAndroidBaklava() {
        assertFalse(CustomTabActivityNavigationController.supportsPredictiveBackGesture());

        // Sets the Android version to Baklava.
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();

        assertTrue(CustomTabActivityNavigationController.supportsPredictiveBackGesture());
    }

    // Predictive back is enabled by default on SDK 36+. Pin to older SDKs to
    // test the legacy back navigation path.
    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void getVersionForTesting_ReturnsSetVersion() {
        assertFalse(CustomTabActivityNavigationController.supportsPredictiveBackGesture());

        // Sets the Android version to Baklava.
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();

        assertEquals(
                "The version should be 36, which is the Android API level for Baklava.",
                /*Android 16 API level*/ 36,
                (int) mNavigationController.getVersionForTesting());
    }

    @Test
    public void whenCallbackInvoked_FinishesWithReasonHandledByOS() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                CustomTabActivityNavigationController.HISTOGRAM_FINISH_REASON,
                                FinishReason.HANDLED_BY_OS)
                        .expectNoRecords(BackPressManager.getHistogramForTesting())
                        .build();
        when(mTabController.onlyOneTabRemaining()).thenReturn(true);
        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(true);
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();
        mNavigationController.onSystemNavigation();
        histogramWatcher.assertExpected();

        verify(mFinishHandler).onFinish(FinishReason.HANDLED_BY_OS, true);
    }

    @Test
    public void onStopWithNative_WhenFinishingAndTabbedCctEnabled_RetainsTabs() {
        when(env.intentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        mNavigationController.finish(FinishReason.USER_NAVIGATION);
        mNavigationController.onStopWithNative();

        verify(mTabController).retainTabsOnFinish();
        verify(mTabController, never()).closeAndForgetTab();
    }

    @Test
    public void onStopWithNative_WhenFinishingForOpenInBrowser_ClosesAndForgetsTabs() {
        when(env.intentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        mNavigationController.finish(FinishReason.OPEN_IN_BROWSER);
        mNavigationController.onStopWithNative();

        verify(mTabController).closeAndForgetTab();
        verify(mTabController, never()).retainTabsOnFinish();
    }

    @Test
    public void finish_StopsMediaCaptureExceptOnReparenting() {
        Tab secondaryTab = mock(Tab.class);
        WebContents secondaryWebContents = mock(WebContents.class);
        when(secondaryTab.getWebContents()).thenReturn(secondaryWebContents);
        TabModel regularModel = mock(TabModel.class);
        TabModel incognitoModel = mock(TabModel.class);
        when(regularModel.iterator())
                .thenAnswer(inv -> List.of(env.tabProvider.getTab(), secondaryTab).iterator());
        when(incognitoModel.iterator()).thenAnswer(inv -> List.<Tab>of().iterator());
        TabModelSelector selector = mock(TabModelSelector.class);
        when(selector.getModels()).thenReturn(List.of(regularModel, incognitoModel));
        when(mTabController.getTabModelSelectorIfInitialized()).thenReturn(selector);

        mNavigationController.finish(FinishReason.REPARENTING);
        verify(env.mMediaCaptureJniMock, never()).notifyStopped(any());
        verify(env.mMediaCaptureJniMock, never()).setMediaCaptureBlocked(any(), anyBoolean());

        mNavigationController.onStartWithNative();
        verify(env.mMediaCaptureJniMock).setMediaCaptureBlocked(env.webContents, false);
        verify(env.mMediaCaptureJniMock).setMediaCaptureBlocked(secondaryWebContents, false);

        mNavigationController.finish(FinishReason.USER_NAVIGATION);
        verify(env.mMediaCaptureJniMock).setMediaCaptureBlocked(env.webContents, true);
        verify(env.mMediaCaptureJniMock).setMediaCaptureBlocked(secondaryWebContents, true);
        verify(env.mMediaCaptureJniMock).notifyStopped(env.webContents);
        verify(env.mMediaCaptureJniMock).notifyStopped(secondaryWebContents);
    }

    @Test
    public void onStopWithNative_ActivityFinishingDirectly_StopsMediaCapture() {
        env.activity.finish();
        mNavigationController.onStopWithNative();

        verify(env.mMediaCaptureJniMock).setMediaCaptureBlocked(env.webContents, true);
        verify(env.mMediaCaptureJniMock).notifyStopped(env.webContents);
        verify(mTabController).saveState();
    }

    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void navigateOnBack_TabbedCctWithMultipleTabs_FinishesActivityInsteadOfClosingTab() {
        when(env.intentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        when(mTabController.onlyOneTabRemaining()).thenReturn(false);
        mNavigationController.getTabObserverForTesting().onTabSwapped(env.prepareTab());
        assertTrue(mNavigationController.getHandleBackPressChangedSupplier().get());

        assertTrue(mNavigationController.navigateOnBack(FinishReason.USER_NAVIGATION));

        verify(mFinishHandler).onFinish(FinishReason.USER_NAVIGATION, true);
        verify(mTabController, never()).closeTab();
        verify(mTabController, never()).dispatchBeforeUnloadIfNeeded();
    }

    @Config(sdk = {BaseRobolectricTestRunner.MIN_SDK, 35})
    @Test
    public void navigateOnBack_NonTabbedCctWithMultipleTabs_ClosesCurrentTab() {
        when(env.intentDataProvider.isTabbedCctEnabled()).thenReturn(false);
        when(mTabController.onlyOneTabRemaining()).thenReturn(false);
        when(mTabController.dispatchBeforeUnloadIfNeeded()).thenReturn(false);

        assertTrue(mNavigationController.navigateOnBack(FinishReason.USER_NAVIGATION));

        verify(mTabController).closeTab();
        verify(mFinishHandler, never()).onFinish(anyInt(), anyBoolean());
    }

    @Test
    public void observerDefaultsToOS_WhenTabbedCctHasMultipleTabs() {
        CustomTabActivityNavigationController.enablePredictiveBackGestureForTesting();
        when(env.intentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        when(mTabController.onlyOneTabRemaining()).thenReturn(false);
        when(mTabController.getTabCount()).thenReturn(2);

        mNavigationController.getTabObserverForTesting().onTabSwapped(env.prepareTab());
        assertFalse(mNavigationController.getHandleBackPressChangedSupplier().get());

        mNavigationController.onSystemNavigation();
        verify(mFinishHandler).onFinish(FinishReason.HANDLED_BY_OS, true);
        verify(mTabController, never()).closeTab();

        mNavigationController.onStopWithNative();
        verify(mTabController).retainTabsOnFinish();
        verify(mTabController, never()).closeAndForgetTab();
    }
}
