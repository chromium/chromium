// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.incognito;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.verify;

import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;

import android.app.Activity;
import android.app.ActivityManager.AppTask;
import android.content.Intent;
import android.os.Build.VERSION_CODES;

import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.tab_activity_glue.ReparentingTabsTask;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.util.AndroidTaskUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.List;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

/** Integration tests for {@link IncognitoProfileDestroyer}. */
@RunWith(ChromeJUnit4ClassRunner.class)
public class IncognitoProfileDestroyerIntegrationTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private TabModel mIncognitoTabModel;
    private IncognitoNewTabPageStation mIncognitoNtp;
    private WebPageStation mFirstPage;

    @Mock ProfileManager.Observer mMockProfileManagerObserver;

    @Before
    public void setUp() throws InterruptedException {
        mFirstPage = mCtaTestRule.startOnBlankPage();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> ProfileManager.removeObserver(mMockProfileManagerObserver));
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void test_switchToRegularModeWithoutAnyTab_profileDestroyed() throws ExecutionException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ProfileManager.addObserver(mMockProfileManagerObserver);
                    mIncognitoTabModel =
                            mCtaTestRule.getActivity().getTabModelSelector().getModel(true);
                });
        // Switch to incognito mode while there is no incognito tab.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCtaTestRule.getActivity().getTabModelSelector().selectModel(true));

        // Verify the profile is created when switched to incognito and the TabModel now has an
        // incognito Profile
        assertIncognitoProfileStillAlive();

        // Switch back to regular mode.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCtaTestRule.getActivity().getTabModelSelector().selectModel(false));

        // Verify the incognito Profile was destroyed
        assertIncognitoProfileDestroyed();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    public void test_closeOnlyTab_profileDestroyed() throws ExecutionException {
        // Open a single incognito tab
        setupIncognitoTab();
        Tab onlyTab = ThreadUtils.runOnUiThreadBlocking(mIncognitoNtp::getTab);

        // Verify the tab is opened and the TabModel now has an incognito Profile
        assertEquals(1, getTabCountOnUiThread(mIncognitoTabModel));
        assertIncognitoProfileStillAlive();

        // Close the incognito tab
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mIncognitoTabModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(onlyTab).allowUndo(false).build(),
                                        /* allowDialog= */ false));

        // Verify the incognito Profile was destroyed.
        assertIncognitoProfileDestroyed();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    public void test_closeOneOfTwoTabs_profileNotDestroyed() throws ExecutionException {
        // Open two incognito tabs
        setupIncognitoTab();
        Tab firstTab = ThreadUtils.runOnUiThreadBlocking(mIncognitoNtp::getTab);
        mIncognitoNtp.openNewIncognitoTabFast();

        // Verify the tabs are opened and the TabModel now has an incognito Profile
        assertEquals(2, getTabCountOnUiThread(mIncognitoTabModel));
        assertIncognitoProfileStillAlive();

        // Close one incognito tab
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mIncognitoTabModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(firstTab)
                                                .allowUndo(false)
                                                .build(),
                                        /* allowDialog= */ false));

        // Verify the incognito Profile was not destroyed
        assertIncognitoProfileStillAlive();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void test_switchToRegularModeWithOneTab_profileNotDestroyed() throws ExecutionException {
        // Open a single incognito tab.
        setupIncognitoTab();
        Tab firstTab = ThreadUtils.runOnUiThreadBlocking(mIncognitoNtp::getTab);

        // Verify the tab is opened and the TabModel now has an incognito Profile.
        assertEquals(1, getTabCountOnUiThread(mIncognitoTabModel));
        assertIncognitoProfileStillAlive();

        // Switch to regular mode.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCtaTestRule.getActivity().getTabModelSelector().selectModel(false));

        // Verify the incognito Profile was not destroyed.
        assertIncognitoProfileStillAlive();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void test_closeTabsWhenInactive_profileDestroyed() throws ExecutionException {
        // Open a single incognito tab.
        setupIncognitoTab();
        Tab firstTab = ThreadUtils.runOnUiThreadBlocking(mIncognitoNtp::getTab);

        // Verify the tab is opened and the TabModel now has an incognito Profile.
        assertEquals(1, getTabCountOnUiThread(mIncognitoTabModel));
        assertIncognitoProfileStillAlive();

        // Switch to regular mode.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCtaTestRule.getActivity().getTabModelSelector().selectModel(false));

        // Close the incognito tab.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mIncognitoTabModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(firstTab)
                                                .allowUndo(false)
                                                .build(),
                                        /* allowDialog= */ false));

        // Verify the incognito Profile was destroyed.
        assertIncognitoProfileDestroyed();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    // TODO(crbug.com/457847264): Change to @Restriction(DeviceFormFactor.PHONE) after launch
    @DisableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    public void test_ActivateAfterEmpty() throws ExecutionException {
        // Open a single incognito tab.
        setupIncognitoTab();
        Tab firstTab = ThreadUtils.runOnUiThreadBlocking(mIncognitoNtp::getTab);
        assertEquals(1, getTabCountOnUiThread(mIncognitoTabModel));
        assertIncognitoProfileStillAlive();

        // Close the incognito tab. Then set the incognito tab model back to being active back and
        // forth. This should not crash. This can happen due to some UI latency.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Profile incognitoProfile = mIncognitoTabModel.getProfile();
                    mIncognitoTabModel
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(firstTab).allowUndo(false).build(),
                                    /* allowDialog= */ false);
                    assertNotNull(incognitoProfile);
                    assertTrue(incognitoProfile.shutdownStarted());

                    var tabModelSelector = mCtaTestRule.getActivity().getTabModelSelector();
                    tabModelSelector.selectModel(true);
                    tabModelSelector.selectModel(false);
                });

        // Verify the incognito Profile was destroyed.
        assertIncognitoProfileDestroyed();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    @DisableFeatures({ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION})
    public void test_finishIncognitoWindow_enforceIsolationDisabled_profileDestroyed()
            throws ExecutionException {
        setupIncognitoTab();
        ChromeTabbedActivity incognitoActivity = mIncognitoNtp.getActivity();
        assertTrue(incognitoActivity.isIncognitoWindow());
        assertIncognitoProfileStillAlive();

        // Simulate closing the Incognito window via the OS close ("X") button.
        finishAndRemoveTask(incognitoActivity);

        assertIncognitoProfileDestroyedOnOriginalProfile();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    @DisableFeatures({ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION})
    // Android 17 removes the task from Recents once its last activity finishes, so the closed
    // window's task cannot linger there.
    @DisableIf.Build(
            sdk_is_greater_than = VERSION_CODES.BAKLAVA,
            message = "https://crbug.com/571500377")
    public void test_finishIncognitoWindowTaskStaysInRecents_profileDestroyed()
            throws ExecutionException {
        setupIncognitoTab();
        ChromeTabbedActivity incognitoActivity = mIncognitoNtp.getActivity();
        assertTrue(incognitoActivity.isIncognitoWindow());
        assertIncognitoProfileStillAlive();

        // A plain finish() leaves the task in Recents, unlike finishAndRemoveTask(). The closed
        // task must not be mistaken for an unloaded window that may still hold Incognito tabs.
        int taskId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            int id = incognitoActivity.getTaskId();
                            incognitoActivity.finish();
                            return id;
                        });
        ApplicationTestUtils.waitForActivityState(incognitoActivity, Stage.DESTROYED);
        try {
            assertNotNull(
                    "The closed window's task should stay in Recents.",
                    AndroidTaskUtils.getAppTaskFromId(
                            ContextUtils.getApplicationContext(), taskId));

            assertIncognitoProfileDestroyedOnOriginalProfile();
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        AppTask task =
                                AndroidTaskUtils.getAppTaskFromId(
                                        ContextUtils.getApplicationContext(), taskId);
                        if (task != null) task.finishAndRemoveTask();
                    });
        }
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    @DisableFeatures({ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION})
    public void test_finishIncognitoWindow_cookiesNotPreservedInNewIncognitoWindow()
            throws ExecutionException, TimeoutException {
        String cookieUrl =
                mCtaTestRule.getTestServer().getURL("/chrome/test/data/android/cookie.html");

        setupIncognitoTab();
        WebPageStation firstIncognitoPage = mIncognitoNtp.loadWebPageProgrammatically(cookieUrl);
        Tab firstTab = firstIncognitoPage.getTab();
        JavaScriptUtils.executeJavaScriptAndWaitForResult(firstTab.getWebContents(), "setCookie()");
        assertEquals(
                "\"Foo=Bar\"",
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                        firstTab.getWebContents(), "getCookie()"));

        // Close the Incognito window via OS close ("X") rather than closing the tab.
        finishAndRemoveTask(firstIncognitoPage.getActivity());
        assertIncognitoProfileDestroyedOnOriginalProfile();

        // Opening a fresh Incognito window must not inherit cookies from the closed window.
        IncognitoNewTabPageStation secondIncognitoNtp =
                mFirstPage.openNewIncognitoTabOrWindowFast();
        ChromeTabbedActivity secondIncognitoActivity = secondIncognitoNtp.getActivity();
        try {
            WebPageStation secondIncognitoPage =
                    secondIncognitoNtp.loadWebPageProgrammatically(cookieUrl);
            String cookies =
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            secondIncognitoPage.getTab().getWebContents(), "getCookie()");
            if (cookies.equalsIgnoreCase("null")) cookies = "\"\"";
            assertEquals("\"\"", cookies);
        } finally {
            finishAndRemoveTask(secondIncognitoActivity);
        }
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @DisableFeatures({
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW,
        ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION
    })
    public void test_finishMixedWindowWithIncognitoTab_profileDestroyed()
            throws ExecutionException {
        IncognitoNewTabPageStation secondIncognitoNtp =
                mFirstPage.openNewWindowFast().openNewIncognitoTabFast();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ProfileManager.addObserver(mMockProfileManagerObserver);
                    mIncognitoTabModel = secondIncognitoNtp.getTabModel();
                });
        assertIncognitoProfileStillAlive();

        // Simulate closing the second MIXED window via the OS close ("X") button.
        finishAndRemoveTask(secondIncognitoNtp.getActivity());

        assertIncognitoProfileDestroyedOnOriginalProfile();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures({ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW})
    @DisableFeatures({ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION})
    public void test_finishOneOfTwoIncognitoWindows_profileNotDestroyedUntilLastCloses()
            throws ExecutionException {
        setupIncognitoTab();
        ChromeTabbedActivity firstIncognitoActivity = mIncognitoNtp.getActivity();
        IncognitoNewTabPageStation secondIncognitoNtp = mIncognitoNtp.openNewIncognitoWindowFast();
        ChromeTabbedActivity secondIncognitoActivity = secondIncognitoNtp.getActivity();
        assertIncognitoProfileStillAlive();

        Profile originalProfile = mCtaTestRule.getProfile(/* incognito= */ false);
        try {
            // Closing the first Incognito window must keep the OTR profile alive while the second
            // Incognito window is still open.
            finishAndRemoveTask(firstIncognitoActivity);
            assertTrue(ThreadUtils.runOnUiThreadBlocking(originalProfile::hasPrimaryOtrProfile));
            verify(mMockProfileManagerObserver, never()).onProfileDestroyed(any());
        } finally {
            finishAndRemoveTask(secondIncognitoActivity);
        }

        // Closing the final Incognito window destroys the OTR profile.
        assertIncognitoProfileDestroyedOnOriginalProfile();
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @DisableFeatures({
        ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW,
        ChromeFeatureList.ENFORCE_INCOGNITO_ISOLATION
    })
    public void test_finishMixedWindowWhileIncognitoTabReparenting_profileNotDestroyed() {
        ChromeTabbedActivity firstActivity = mCtaTestRule.getActivity();
        IncognitoNewTabPageStation secondIncognitoNtp =
                mFirstPage.openNewWindowFast().openNewIncognitoTabFast();
        ChromeTabbedActivity secondActivity = secondIncognitoNtp.getActivity();
        Tab incognitoTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ProfileManager.addObserver(mMockProfileManagerObserver);
                            mIncognitoTabModel = secondIncognitoNtp.getTabModel();
                            return mIncognitoTabModel.getTabAt(0);
                        });
        // Give the tab a live renderer that keeps the OTR profile's render process host alive.
        String url = mCtaTestRule.getTestServer().getURL("/chrome/test/data/android/simple.html");
        ChromeTabUtils.loadUrlOnUiThread(incognitoTab, url);
        CriteriaHelper.pollUiThread(
                () -> url.equals(incognitoTab.getUrl().getSpec()) && !incognitoTab.isLoading());

        // Park the tab as a cross-window move does: it leaves the source window right away, and
        // the destination window adopts it later.
        Intent reparentIntent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Intent intent = new Intent();
                            MultiWindowUtils.setOpenInOtherWindowIntentExtras(
                                    intent, secondActivity, firstActivity.getClass());
                            ReparentingTabsTask.from(List.of(incognitoTab))
                                    .setupIntent(intent, /* finalizeCallback= */ null);
                            return intent;
                        });

        // The source window closes before the destination window adopts the tab.
        finishAndRemoveTask(secondActivity);
        // AsyncTabParamsManager's IncognitoTabHost still reports the parked tab.
        verify(mMockProfileManagerObserver, never()).onProfileDestroyed(any());

        ThreadUtils.runOnUiThreadBlocking(() -> firstActivity.onNewIntent(reparentIntent));
        CriteriaHelper.pollUiThread(
                () -> firstActivity.getTabModelSelector().getModel(true).getCount() == 1);

        verify(mMockProfileManagerObserver, never()).onProfileDestroyed(any());
    }

    /** Simulates closing a window via the OS close ("X") button, which also removes its task. */
    private static void finishAndRemoveTask(Activity activity) {
        int taskId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            int id = activity.getTaskId();
                            if (!activity.isDestroyed()) activity.finishAndRemoveTask();
                            return id;
                        });
        ApplicationTestUtils.waitForActivityState(activity, Stage.DESTROYED);
        CriteriaHelper.pollInstrumentationThread(
                () ->
                        AndroidTaskUtils.getAppTaskFromId(
                                        ContextUtils.getApplicationContext(), taskId)
                                == null);
    }

    private void assertIncognitoProfileStillAlive() throws ExecutionException {
        Profile incognitoProfile =
                ThreadUtils.runOnUiThreadBlocking(() -> mIncognitoTabModel.getProfile());
        assertNotNull(incognitoProfile);
        verify(mMockProfileManagerObserver, never()).onProfileDestroyed(any());
    }

    private void assertIncognitoProfileDestroyed() throws ExecutionException {
        verify(
                        mMockProfileManagerObserver,
                        timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).atLeastOnce())
                .onProfileDestroyed(any());
        Profile incognitoProfile =
                ThreadUtils.runOnUiThreadBlocking(() -> mIncognitoTabModel.getProfile());
        assertNull(incognitoProfile);
    }

    private void assertIncognitoProfileDestroyedOnOriginalProfile() {
        verify(
                        mMockProfileManagerObserver,
                        timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).atLeastOnce())
                .onProfileDestroyed(any());
        Profile originalProfile = mCtaTestRule.getProfile(/* incognito= */ false);
        CriteriaHelper.pollUiThread(() -> !originalProfile.hasPrimaryOtrProfile());
    }

    private void setupIncognitoTab() {
        mIncognitoNtp = mFirstPage.openNewIncognitoTabOrWindowFast();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ProfileManager.addObserver(mMockProfileManagerObserver);
                    mIncognitoTabModel = mIncognitoNtp.getTabModel();
                });
    }
}
