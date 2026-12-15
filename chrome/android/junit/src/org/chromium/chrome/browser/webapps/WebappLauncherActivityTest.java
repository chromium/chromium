// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.Application;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import android.os.BadParcelableException;
import android.os.Build;
import android.os.Bundle;
import android.os.Parcel;
import android.os.Parcelable;
import android.util.Base64;

import androidx.browser.trusted.sharing.ShareData;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.IntentUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.browserservices.intents.WebappIntentUtils;
import org.chromium.chrome.browser.customtabs.content.WebAppLaunchHandler;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.SadTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.test.util.browser.webapps.WebApkIntentDataProviderBuilder;
import org.chromium.components.webapk.lib.client.WebApkValidator;
import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.components.webapps.WebappsUtils;
import org.chromium.components.webapps.WebappsUtilsJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;
import org.chromium.webapk.lib.common.WebApkConstants;
import org.chromium.webapk.test.WebApkTestHelper;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.function.BiConsumer;
import java.util.function.Consumer;

/** JUnit test for WebappLauncherActivity. */
@RunWith(BaseRobolectricTestRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE)
public class WebappLauncherActivityTest {
    private static final String WEBAPK_PACKAGE_NAME = "org.chromium.webapk.test_package";
    private static final String START_URL = "https://www.google.com/scope/a_is_for_apple";
    private static final String SCOPE = "https://www.google.com/scope/";

    private TabWindowManager mMockTabWindowManager;
    private TabModel mMockTabModel;
    private TabCreator mMockTabCreator;
    private WebappsUtils.Natives mWebappsUtilsJni;

    /** {@link WebappLauncherActivity} that fails to start any activity. */
    private static class FailingStartWebappLauncherActivity extends WebappLauncherActivity {
        @Override
        public void startActivity(Intent intent, Bundle options) {
            throw new ActivityNotFoundException("Simulated startActivity failure");
        }
    }

    /**
     * {@link WebappLauncherActivity} that throws {@link SecurityException} on launches carrying
     * read grants, or unconditionally when {@link #mThrowWithoutGrants} is enabled.
     */
    private static class GrantFailureWebappLauncherActivity extends WebappLauncherActivity {
        int mStartAttempts;
        boolean mThrowWithoutGrants;
        final List<Boolean> mHadReadGrant = new ArrayList<>();

        @Override
        public void startActivity(Intent intent, Bundle options) {
            mStartAttempts++;
            boolean hasClipData = intent.getClipData() != null;
            boolean hasReadFlag = (intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0;
            mHadReadGrant.add(hasClipData && hasReadFlag);
            if (mThrowWithoutGrants || hasClipData || hasReadFlag) {
                throw new SecurityException("Simulated URI grant failure");
            }
            super.startActivity(intent, options);
        }
    }

    @Before
    public void setUp() {
        WebApkValidator.setDisableValidationForTesting(true);
        mWebappsUtilsJni = mock(WebappsUtils.Natives.class);
        WebappsUtilsJni.setInstanceForTesting(mWebappsUtilsJni);
        mMockTabWindowManager = mock(TabWindowManager.class);
        mMockTabModel = mock(TabModel.class);
        mMockTabCreator = mock(TabCreator.class);
        when(mMockTabModel.getTabCreator()).thenReturn(mMockTabCreator);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mMockTabWindowManager);
    }

    @After
    public void tearDown() {
        WebApkReparentingHandler.getInstance().clear();
        WebAppLaunchHandler.clearVerifiedDataForTesting();
    }

    private Tab createReparentableMockTab(int tabId) {
        Tab mockTab = mock(Tab.class);
        when(mockTab.getId()).thenReturn(tabId);
        when(mockTab.getUserDataHost()).thenReturn(new UserDataHost());
        when(mockTab.isTabInBrowser()).thenReturn(true);
        when(mockTab.getWebContents()).thenReturn(mock(WebContents.class));
        when(mockTab.getUrl()).thenReturn(new GURL(START_URL));
        return mockTab;
    }

    /**
     * Test that WebappLauncherActivity modifies the passed-in intent so that
     * WebApkIntentDataProviderFactory#create() returns null if the intent does not refer to a valid
     * WebAPK.
     */
    @Test
    public void testTryCreateWebappInfoAltersIntentIfNotValidWebApk() {
        WebApkValidator.setDisableValidationForTesting(false);

        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);

        assertNotNull(WebApkIntentDataProviderFactory.create(intent));
        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();
        assertNull(WebApkIntentDataProviderFactory.create(intent));
    }

    /** Test the launch intent created by {@link WebappLauncherActivity} for old-style WebAPKs. */
    @Test
    public void testOldStyleLaunchIntent() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertEquals(WebappActivity.class.getName(), launchIntent.getComponent().getClassName());
        // WebAPK package name should be part of the intent URI to enable launching multiple
        // WebAPKs.
        assertEquals("webapp://webapk-" + WEBAPK_PACKAGE_NAME, launchIntent.getDataString());
        assertTrue((launchIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
        assertFalse(
                IntentUtils.safeGetBooleanExtra(
                        launchIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));
        assertNotNull(WebApkIntentDataProviderFactory.create(launchIntent));
    }

    /** Test the launch intent created by {@link WebappLauncherActivity} for new-style WebAPKs. */
    @Test
    public void testNewStyleLaunchIntent() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        intent.putExtra(WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK, true);
        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertEquals(
                SameTaskWebApkActivity.class.getName(), launchIntent.getComponent().getClassName());
        assertEquals(0, launchIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK);
        assertNotNull(WebApkIntentDataProviderFactory.create(launchIntent));
    }

    /**
     * Test that WebappLauncherActivity unpacks the reparenting token into a trusted tab ID, sets
     * EXTRA_SKIP_LOAD_ON_REPARENTING, and opens a replacement NTP before detaching when the tab is
     * the last remaining tab in its TabModel.
     */
    @Test
    public void testReparentingTokenUnpackedToTabId_OpensNtpWhenLastTabInModel() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        final int tabId = 10;
        Tab mockTab = createReparentableMockTab(tabId);
        when(mMockTabWindowManager.getTabModelForTab(mockTab)).thenReturn(mMockTabModel);
        when(mMockTabModel.getCount()).thenReturn(1);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        intent, mockTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();
        Intent launchIntent = getNextStartedActivity();
        assertEquals(tabId, IntentHandler.getTabId(launchIntent));
        assertTrue(
                IntentUtils.safeGetBooleanExtra(
                        launchIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));

        // The replacement NTP must be opened before detaching the tab so the TabModel never
        // transiently drops to zero tabs.
        InOrder inOrder = inOrder(mMockTabCreator, mockTab);
        inOrder.verify(mMockTabCreator).launchNtp(TabLaunchType.FROM_CHROME_UI);
        inOrder.verify(mockTab).updateAttachment(null, null);
        AsyncTabParamsManagerSingleton.getInstance().remove(tabId);
    }

    /**
     * Test that when other tabs remain in the originating TabModel, reparenting detaches the tab
     * without opening a replacement NTP.
     */
    @Test
    public void testReparentingDoesNotOpenNtpWhenOtherTabsRemainInModel() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        final int tabId = 11;
        Tab mockTab = createReparentableMockTab(tabId);
        when(mMockTabWindowManager.getTabModelForTab(mockTab)).thenReturn(mMockTabModel);
        when(mMockTabModel.getCount()).thenReturn(2);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        intent, mockTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();
        Intent launchIntent = getNextStartedActivity();
        assertEquals(tabId, IntentHandler.getTabId(launchIntent));
        verify(mockTab).updateAttachment(null, null);
        verify(mMockTabCreator, never()).launchNtp(anyInt());
        AsyncTabParamsManagerSingleton.getInstance().remove(tabId);
    }

    /**
     * Test that the reparenting token is one-shot: once a matching token has been received, state
     * is cleared even if reparenting does not proceed, and replaying the intent is a no-op.
     */
    @Test
    public void testReparentingTokenIsOneShot() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        final int tabId = 12;
        Tab mockTab = createReparentableMockTab(tabId);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        intent, mockTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);

        // First attempt with a mismatched URL consumes the matching token and clears state.
        Intent mismatchedUrlIntent = new Intent(intent);
        mismatchedUrlIntent.putExtra(
                WebappConstants.EXTRA_URL, "https://www.google.com/scope/other");
        assertEquals(
                Tab.INVALID_TAB_ID,
                WebApkReparentingHandler.getInstance().getTabIdForReparenting(mismatchedUrlIntent));

        // Second attempt with the original valid intent must now fail because the token was used.
        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();
        Intent launchIntent = getNextStartedActivity();
        assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getTabId(launchIntent));
        assertFalse(
                IntentUtils.safeGetBooleanExtra(
                        launchIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));
        verify(mockTab, never()).updateAttachment(any(), any());
        verify(mMockTabCreator, never()).launchNtp(anyInt());
    }

    /**
     * Test that a bounce with a missing or mismatched token doesn't consume the pending state, so
     * the real bounce still reparents the tab.
     */
    @Test
    public void testReparentingStateKeptForMismatchedToken() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        final int tabId = 17;
        Tab mockTab = createReparentableMockTab(tabId);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        intent, mockTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);

        Intent noTokenIntent = new Intent(intent);
        noTokenIntent.removeExtra(WebApkReparentingHandler.EXTRA_WEBAPK_REPARENT_TOKEN);
        assertEquals(
                Tab.INVALID_TAB_ID,
                WebApkReparentingHandler.getInstance().getTabIdForReparenting(noTokenIntent));

        byte[] wrongToken =
                intent.getByteArrayExtra(WebApkReparentingHandler.EXTRA_WEBAPK_REPARENT_TOKEN)
                        .clone();
        wrongToken[0] ^= 1;
        Intent wrongTokenIntent = new Intent(intent);
        wrongTokenIntent.putExtra(WebApkReparentingHandler.EXTRA_WEBAPK_REPARENT_TOKEN, wrongToken);
        assertEquals(
                Tab.INVALID_TAB_ID,
                WebApkReparentingHandler.getInstance().getTabIdForReparenting(wrongTokenIntent));

        // The bounce with the real token still reparents the tab.
        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();
        assertEquals(tabId, IntentHandler.getTabId(getNextStartedActivity()));
        verify(mockTab).updateAttachment(null, null);
        AsyncTabParamsManagerSingleton.getInstance().remove(tabId);
    }

    /**
     * Test that reparenting is skipped when the originating tab is closing or has navigated out of
     * scope before the WebAPK launch bounce arrives.
     */
    @Test
    public void testReparentingSkippedWhenTabClosingOrOutOfScope() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        // Case 1: Tab is closing.
        Tab closingTab = createReparentableMockTab(13);
        when(closingTab.isClosing()).thenReturn(true);
        Intent closingIntent =
                WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        closingIntent, closingTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
        Robolectric.buildActivity(WebappLauncherActivity.class, closingIntent).create();
        assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getTabId(getNextStartedActivity()));
        verify(closingTab, never()).updateAttachment(any(), any());
        verify(mMockTabCreator, never()).launchNtp(anyInt());

        // Case 2: Tab navigated out of scope.
        Tab outOfScopeTab = createReparentableMockTab(14);
        when(outOfScopeTab.getUrl()).thenReturn(new GURL("https://www.example.com/out_of_scope"));
        Intent outOfScopeIntent =
                WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        outOfScopeIntent, outOfScopeTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
        Robolectric.buildActivity(WebappLauncherActivity.class, outOfScopeIntent).create();
        assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getTabId(getNextStartedActivity()));
        verify(outOfScopeTab, never()).updateAttachment(any(), any());
        verify(mMockTabCreator, never()).launchNtp(anyInt());
    }

    /**
     * Test that tabs outside the main browser app (e.g. in a Custom Tab or WebAPK window) and
     * off-the-record tabs are not prepared for reparenting, so the WebAPK launches normally and the
     * tab stays in its activity.
     */
    @Test
    public void testReparentingSkippedForNonBrowserOrOffTheRecordTab() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        // Case 1: Tab outside the main browser app. isCustomTab() stays false, as it is for tabs
        // in a WebAPK window.
        Tab nonBrowserTab = createReparentableMockTab(15);
        when(nonBrowserTab.isTabInBrowser()).thenReturn(false);
        Intent nonBrowserTabIntent =
                WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        nonBrowserTabIntent, nonBrowserTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
        assertFalse(
                nonBrowserTabIntent.hasExtra(WebApkReparentingHandler.EXTRA_WEBAPK_REPARENT_TOKEN));
        Robolectric.buildActivity(WebappLauncherActivity.class, nonBrowserTabIntent).create();
        assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getTabId(getNextStartedActivity()));
        verify(nonBrowserTab, never()).updateAttachment(any(), any());

        // Case 2: Off-the-record tab.
        Tab offTheRecordTab = createReparentableMockTab(16);
        when(offTheRecordTab.isOffTheRecord()).thenReturn(true);
        Intent offTheRecordIntent =
                WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        offTheRecordIntent, offTheRecordTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
        assertFalse(
                offTheRecordIntent.hasExtra(WebApkReparentingHandler.EXTRA_WEBAPK_REPARENT_TOKEN));
        Robolectric.buildActivity(WebappLauncherActivity.class, offTheRecordIntent).create();
        assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getTabId(getNextStartedActivity()));
        verify(offTheRecordTab, never()).updateAttachment(any(), any());
        verify(mMockTabCreator, never()).launchNtp(anyInt());
    }

    /**
     * Test that reparenting is skipped if the originating tab can no longer be shown as is by the
     * time the WebAPK launch bounce arrives, e.g. because it was destroyed, discarded, crashed or
     * shows an error page.
     */
    @Test
    public void testReparentingSkippedWhenTabCannotBeShownAsIs() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        List<Consumer<Tab>> tabStateChanges =
                Arrays.asList(
                        tab -> when(tab.isDestroyed()).thenReturn(true),
                        tab -> when(tab.isDetachedFromActivity()).thenReturn(true),
                        tab -> when(tab.isFrozen()).thenReturn(true),
                        tab -> when(tab.needsReload()).thenReturn(true),
                        tab -> when(tab.getWebContents()).thenReturn(null),
                        tab -> when(tab.isShowingErrorPage()).thenReturn(true),
                        tab -> {
                            when(tab.isInitialized()).thenReturn(true);
                            SadTab sadTab = mock(SadTab.class);
                            when(sadTab.isShowing()).thenReturn(true);
                            SadTab.initForTesting(tab, sadTab);
                        });
        int tabId = 20;
        for (Consumer<Tab> tabStateChange : tabStateChanges) {
            Tab tab = createReparentableMockTab(tabId++);
            Intent intent =
                    WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
            WebApkReparentingHandler.getInstance()
                    .prepareIntentForReparenting(
                            intent, tab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
            tabStateChange.accept(tab);

            Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();
            assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getTabId(getNextStartedActivity()));
            verify(tab, never()).updateAttachment(any(), any());
        }
        verify(mMockTabCreator, never()).launchNtp(anyInt());
    }

    /**
     * Test that pending reparenting state is cleared if the originating tab starts closing, is
     * detached from its activity or crashes before the WebAPK launch bounce arrives.
     */
    @Test
    public void testReparentingStateClearedWhenTabClosesDetachesOrCrashes() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        List<BiConsumer<TabObserver, Tab>> tabEvents =
                Arrays.asList(
                        (observer, tab) -> observer.onClosingStateChanged(tab, true),
                        (observer, tab) -> observer.onActivityAttachmentChanged(tab, null),
                        (observer, tab) -> observer.onCrash(tab));
        int tabId = 30;
        for (BiConsumer<TabObserver, Tab> tabEvent : tabEvents) {
            Tab tab = createReparentableMockTab(tabId++);
            Intent intent =
                    WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
            WebApkReparentingHandler.getInstance()
                    .prepareIntentForReparenting(
                            intent, tab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
            ArgumentCaptor<TabObserver> observerCaptor = ArgumentCaptor.forClass(TabObserver.class);
            verify(tab).addObserver(observerCaptor.capture());
            tabEvent.accept(observerCaptor.getValue(), tab);

            Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();
            assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getTabId(getNextStartedActivity()));
            verify(tab, never()).updateAttachment(any(), any());
        }
        verify(mMockTabCreator, never()).launchNtp(anyInt());
    }

    /**
     * Test that if starting the WebappActivity fails, the originating tab is left untouched in its
     * window and the pending reparenting state is cleared.
     */
    @Test
    public void testReparentingAbortedWhenStartActivityFails() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        final int tabId = 40;
        Tab mockTab = createReparentableMockTab(tabId);
        when(mMockTabWindowManager.getTabModelForTab(mockTab)).thenReturn(mMockTabModel);
        when(mMockTabModel.getCount()).thenReturn(1);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        intent, mockTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
        Robolectric.buildActivity(FailingStartWebappLauncherActivity.class, intent).create();

        assertFalse(AsyncTabParamsManagerSingleton.getInstance().hasParamsForTabId(tabId));
        verify(mockTab, never()).updateAttachment(any(), any());
        verify(mMockTabCreator, never()).launchNtp(anyInt());
        verify(mWebappsUtilsJni, never()).prunePreScopeNavigationHistory(any(), any());
        assertEquals(
                Tab.INVALID_TAB_ID,
                WebApkReparentingHandler.getInstance().getTabIdForReparenting(intent));
    }

    /**
     * Test that reparenting is skipped if a WebappActivity for the WebAPK is already running, since
     * it would receive the launch in onNewIntent() and never adopt the tab.
     */
    @Test
    public void testReparentingSkippedWhenWebappActivityAlreadyRunning() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);
        final int tabId = 41;
        Tab mockTab = createReparentableMockTab(tabId);
        BrowserServicesIntentDataProvider runningDataProvider =
                new WebApkIntentDataProviderBuilder(WEBAPK_PACKAGE_NAME, START_URL).build();
        WebappActivity runningWebappActivity =
                new WebappActivity() {
                    @Override
                    public BrowserServicesIntentDataProvider getIntentDataProvider() {
                        return runningDataProvider;
                    }
                };
        ApplicationStatus.onStateChangeForTesting(runningWebappActivity, ActivityState.CREATED);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        WebApkReparentingHandler.getInstance()
                .prepareIntentForReparenting(
                        intent, mockTab, WEBAPK_PACKAGE_NAME, START_URL, SCOPE);
        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getTabId(launchIntent));
        assertFalse(
                IntentUtils.safeGetBooleanExtra(
                        launchIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));
        assertFalse(AsyncTabParamsManagerSingleton.getInstance().hasParamsForTabId(tabId));
        verify(mockTab, never()).updateAttachment(any(), any());
        verify(mMockTabCreator, never()).launchNtp(anyInt());
        assertEquals(
                Tab.INVALID_TAB_ID,
                WebApkReparentingHandler.getInstance().getTabIdForReparenting(intent));
    }

    /**
     * Test that an intent with only a URL causes an intent to {@link ChromeLauncherActivity} (ie, a
     * "launch in tab" action) rather than an intent to {@link SameTaskWebApkActivity} or {@link
     * WebappActivity}. In particular, that means that this intent did NOT make it past the security
     * checks that ensure that webapp launches must be triggered from trusted intents from Chrome.
     */
    @Test
    public void testUnauthenticatedNonWebApkIntentOpensInTabAndNotWebappMode() {
        Intent intent = new Intent();
        intent.setPackage(RuntimeEnvironment.getApplication().getPackageName());
        intent.putExtra(WebApkConstants.EXTRA_URL, START_URL);

        Activity activity =
                Robolectric.buildActivity(WebappLauncherActivity.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivityForResult().intent;
        assertEquals(
                "org.chromium.chrome.browser.document.ChromeLauncherActivity",
                nextIntent.getComponent().getClassName());

        // And just in case, one with an empty-string WebAPK Package Name.
        intent = new Intent();
        intent.setPackage(RuntimeEnvironment.getApplication().getPackageName());
        intent.putExtra(WebApkConstants.EXTRA_URL, START_URL);
        intent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, "");

        activity = Robolectric.buildActivity(WebappLauncherActivity.class, intent).setup().get();

        nextIntent = Shadows.shadowOf(activity).getNextStartedActivityForResult().intent;
        assertEquals(
                "org.chromium.chrome.browser.document.ChromeLauncherActivity",
                nextIntent.getComponent().getClassName());
    }

    @Test
    public void testWebappLaunchWithMacVerifiedIcon() {
        String icon = "sample_base64_icon";
        byte[] mac = WebappAuthenticator.getMacForUrlAndIcon(START_URL, icon);
        assertNotNull(mac);
        String macB64 = Base64.encodeToString(mac, Base64.DEFAULT);

        Intent intent = new Intent();
        intent.setPackage(RuntimeEnvironment.getApplication().getPackageName());
        intent.setAction(WebappLauncherActivity.ACTION_START_WEBAPP);
        intent.putExtra(WebappConstants.EXTRA_ID, "webapp_id_1");
        intent.putExtra(WebappConstants.EXTRA_URL, START_URL);
        intent.putExtra(WebappConstants.EXTRA_ICON, icon);
        intent.putExtra(WebappConstants.EXTRA_MAC, macB64);

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertEquals(WebappActivity.class.getName(), launchIntent.getComponent().getClassName());
        assertTrue(
                IntentUtils.safeGetBooleanExtra(
                        launchIntent, WebappConstants.EXTRA_IS_ICON_TRUSTED, false));
    }

    @Test
    public void testWebappLaunchWithLegacyMacDoesNotTrustIcon() {
        String icon = "sample_base64_icon";
        byte[] legacyMac = WebappAuthenticator.getMacForUrl(START_URL);
        assertNotNull(legacyMac);
        String macB64 = Base64.encodeToString(legacyMac, Base64.DEFAULT);

        Intent intent = new Intent();
        intent.setPackage(RuntimeEnvironment.getApplication().getPackageName());
        intent.setAction(WebappLauncherActivity.ACTION_START_WEBAPP);
        intent.putExtra(WebappConstants.EXTRA_ID, "webapp_id_2");
        intent.putExtra(WebappConstants.EXTRA_URL, START_URL);
        intent.putExtra(WebappConstants.EXTRA_ICON, icon);
        intent.putExtra(WebappConstants.EXTRA_MAC, macB64);
        intent.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertEquals(WebappActivity.class.getName(), launchIntent.getComponent().getClassName());
        assertFalse(
                IntentUtils.safeGetBooleanExtra(
                        launchIntent, WebappConstants.EXTRA_IS_ICON_TRUSTED, false));
    }

    @Test
    public void testWebappLaunchWithModifiedIconOpensInTab() {
        String icon = "sample_base64_icon";
        byte[] mac = WebappAuthenticator.getMacForUrlAndIcon(START_URL, icon);
        assertNotNull(mac);
        String macB64 = Base64.encodeToString(mac, Base64.DEFAULT);

        Intent intent = new Intent();
        intent.setPackage(RuntimeEnvironment.getApplication().getPackageName());
        intent.setAction(WebappLauncherActivity.ACTION_START_WEBAPP);
        intent.putExtra(WebappConstants.EXTRA_ID, "webapp_id_3");
        intent.putExtra(WebappConstants.EXTRA_URL, START_URL);
        intent.putExtra(WebappConstants.EXTRA_ICON, icon + "_modified");
        intent.putExtra(WebappConstants.EXTRA_MAC, macB64);

        Activity activity =
                Robolectric.buildActivity(WebappLauncherActivity.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivityForResult().intent;
        assertNotNull(nextIntent);
        assertEquals(
                "org.chromium.chrome.browser.document.ChromeLauncherActivity",
                nextIntent.getComponent().getClassName());
    }

    @Test
    public void testWebappLaunchWithShiftedFieldBoundariesOpensInTab() {
        String icon = "PREFIX_SAMPLE_ICON";
        byte[] mac = WebappAuthenticator.getMacForUrlAndIcon(START_URL, icon);
        assertNotNull(mac);
        String macB64 = Base64.encodeToString(mac, Base64.DEFAULT);

        Intent intent = new Intent();
        intent.setPackage(RuntimeEnvironment.getApplication().getPackageName());
        intent.setAction(WebappLauncherActivity.ACTION_START_WEBAPP);
        intent.putExtra(WebappConstants.EXTRA_ID, "webapp_id_4");
        intent.putExtra(WebappConstants.EXTRA_URL, START_URL + "PREFIX_");
        intent.putExtra(WebappConstants.EXTRA_ICON, "SAMPLE_ICON");
        intent.putExtra(WebappConstants.EXTRA_MAC, macB64);

        Activity activity =
                Robolectric.buildActivity(WebappLauncherActivity.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivityForResult().intent;
        assertNotNull(nextIntent);
        assertEquals(
                "org.chromium.chrome.browser.document.ChromeLauncherActivity",
                nextIntent.getComponent().getClassName());
    }

    @Test
    public void testWebappLaunchWithMalformedMacOpensInTab() {
        Intent intent = new Intent();
        intent.setPackage(RuntimeEnvironment.getApplication().getPackageName());
        intent.setAction(WebappLauncherActivity.ACTION_START_WEBAPP);
        intent.putExtra(WebappConstants.EXTRA_ID, "webapp_id_5");
        intent.putExtra(WebappConstants.EXTRA_URL, START_URL);
        intent.putExtra(WebappConstants.EXTRA_ICON, "sample_base64_icon");
        intent.putExtra(WebappConstants.EXTRA_MAC, "!@#$invalid_base64%$#@!");

        Activity activity =
                Robolectric.buildActivity(WebappLauncherActivity.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivityForResult().intent;
        assertNotNull(nextIntent);
        assertEquals(
                "org.chromium.chrome.browser.document.ChromeLauncherActivity",
                nextIntent.getComponent().getClassName());
    }

    private void registerWebApk(String webApkPackage, String startUrl) {
        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, START_URL);
        WebApkTestHelper.registerWebApkWithMetaData(
                webApkPackage, bundle, /* shareTargetMetaData= */ null);
        WebApkTestHelper.addIntentFilterForUrl(webApkPackage, startUrl);
    }

    private Intent getNextStartedActivity() {
        return shadowOf((Application) ApplicationProvider.getApplicationContext())
                .getNextStartedActivity();
    }

    private static void assertShareUriReadGrants(Intent intent, Uri... expectedUris) {
        ClipData clipData = intent.getClipData();
        if (expectedUris.length == 0) {
            assertNull(clipData);
            assertEquals(0, intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
            return;
        }
        assertNotNull(clipData);
        assertEquals(expectedUris.length, clipData.getItemCount());
        for (int i = 0; i < expectedUris.length; i++) {
            assertEquals(expectedUris[i], clipData.getItemAt(i).getUri());
        }
        assertTrue((intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
    }

    @Test
    public void testWebApkShareIntent_StashesVerifiedShareData() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Uri uri = Uri.parse("content://org.chromium.webapk.test/file.jpg");
        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        intent.setAction(Intent.ACTION_SEND);
        intent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                "ShareActivity");
        ArrayList<Uri> uris = new ArrayList<>();
        uris.add(uri);
        intent.putExtra(Intent.EXTRA_STREAM, uris);
        intent.putExtra(Intent.EXTRA_SUBJECT, "title");
        intent.putExtra(Intent.EXTRA_TEXT, "text");

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        ShareData verifiedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchIntent);
        assertNotNull(verifiedData);
        assertEquals("title", verifiedData.title);
        assertEquals("text", verifiedData.text);
        assertEquals(1, verifiedData.uris.size());
        assertEquals(uri, verifiedData.uris.get(0));
        assertShareUriReadGrants(launchIntent, uri);
    }

    @Test
    public void testWebApkLaunch_StripsSpoofedVerifiedShareData() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        ShareData spoofedData =
                new ShareData(
                        "spoofed", "spoofed", Arrays.asList(Uri.parse("content://victim/secret")));
        WebAppLaunchHandler.stashVerifiedShareDataForTesting(intent, spoofedData);

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertFalse(launchIntent.hasExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN));
        assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(launchIntent));
        assertShareUriReadGrants(launchIntent);
    }

    @Test
    public void testWebApkShareIntent_TextOnlyShare_DoesNotStashVerifiedShareData() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        intent.setAction(Intent.ACTION_SEND);
        intent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                "ShareActivity");
        intent.putExtra(Intent.EXTRA_SUBJECT, "title");
        intent.putExtra(Intent.EXTRA_TEXT, "text");

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertFalse(launchIntent.hasExtra(WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN));
        assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(launchIntent));
        assertShareUriReadGrants(launchIntent);
    }

    @Test
    public void testWebApkShareIntent_InvalidSchemeUri_FilteredOut() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Uri fileSchemeUri = Uri.parse("file:///sdcard/malicious.txt");
        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        intent.setAction(Intent.ACTION_SEND);
        intent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                "ShareActivity");
        ArrayList<Uri> uris = new ArrayList<>();
        uris.add(fileSchemeUri);
        intent.putExtra(Intent.EXTRA_STREAM, uris);

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        ShareData verifiedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchIntent);
        assertNotNull(verifiedData);
        assertTrue(verifiedData.uris.isEmpty());
        assertShareUriReadGrants(launchIntent);
    }

    @Test
    public void testWebApkShareIntent_PartialFiltering_InvalidAndValidUri() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Uri fileSchemeUri = Uri.parse("file:///sdcard/malicious.txt");
        Uri validContentUri = Uri.parse("content://org.chromium.webapk.test/valid.jpg");
        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        intent.setAction(Intent.ACTION_SEND);
        intent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                "ShareActivity");
        ArrayList<Uri> uris = new ArrayList<>();
        uris.add(fileSchemeUri);
        uris.add(validContentUri);
        intent.putExtra(Intent.EXTRA_STREAM, uris);

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        ShareData verifiedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchIntent);
        assertNotNull(verifiedData);
        assertEquals(1, verifiedData.uris.size());
        assertEquals(validContentUri, verifiedData.uris.get(0));
        assertShareUriReadGrants(launchIntent, validContentUri);
    }

    @Test
    public void testWebApkShareIntent_RetriesWithoutGrantsOnSecurityException() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Uri uri = Uri.parse("content://org.chromium.webapk.test/file.jpg");
        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        intent.setAction(Intent.ACTION_SEND);
        intent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                "ShareActivity");
        intent.putExtra(Intent.EXTRA_STREAM, new ArrayList<>(Arrays.asList(uri)));
        intent.putExtra(Intent.EXTRA_SUBJECT, "title");
        intent.putExtra(Intent.EXTRA_TEXT, "text");

        GrantFailureWebappLauncherActivity activity =
                Robolectric.buildActivity(GrantFailureWebappLauncherActivity.class, intent)
                        .create()
                        .get();

        assertEquals(2, activity.mStartAttempts);
        assertEquals(Arrays.asList(true, false), activity.mHadReadGrant);
        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertShareUriReadGrants(launchIntent);
        ShareData verifiedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchIntent);
        assertNotNull(verifiedData);
        assertEquals("title", verifiedData.title);
        assertEquals("text", verifiedData.text);
        assertEquals(Arrays.asList(uri), verifiedData.uris);
    }

    @Test
    public void testNonShareLaunch_SecurityExceptionPropagatesWithoutRetry() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        ActivityController<GrantFailureWebappLauncherActivity> controller =
                Robolectric.buildActivity(GrantFailureWebappLauncherActivity.class, intent);
        GrantFailureWebappLauncherActivity activity = controller.get();
        activity.mThrowWithoutGrants = true;

        assertThrows(SecurityException.class, controller::create);
        assertEquals(1, activity.mStartAttempts);
        assertEquals(Arrays.asList(false), activity.mHadReadGrant);
        assertNull(getNextStartedActivity());
    }

    private String registerWebApkWithShareTarget() {
        Bundle shareActivityBundle = new Bundle();
        shareActivityBundle.putString(WebApkMetaDataKeys.SHARE_ACTION, "/share.html");
        Bundle metaData = new Bundle();
        metaData.putString(WebApkMetaDataKeys.START_URL, START_URL);
        WebApkTestHelper.registerWebApkWithMetaData(
                WEBAPK_PACKAGE_NAME, metaData, new Bundle[] {shareActivityBundle});
        WebApkTestHelper.addIntentFilterForUrl(WEBAPK_PACKAGE_NAME, START_URL);
        return WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);
    }

    private void assertInvalidStreamShareDropped(
            Intent incomingIntent, String expectedTitle, String expectedText) {
        Activity launcherActivity =
                Robolectric.buildActivity(WebappLauncherActivity.class, incomingIntent)
                        .create()
                        .get();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertFalse(launchIntent.hasExtra(Intent.EXTRA_STREAM));
        assertEquals(expectedTitle, launchIntent.getStringExtra(Intent.EXTRA_SUBJECT));
        assertEquals(expectedText, launchIntent.getStringExtra(Intent.EXTRA_TEXT));
        assertNull(WebAppLaunchHandler.getVerifiedShareDataForTesting(launchIntent));
        assertShareUriReadGrants(launchIntent);

        for (Intent intent : new Intent[] {launchIntent, incomingIntent}) {
            BrowserServicesIntentDataProvider provider =
                    WebApkIntentDataProviderFactory.create(intent);
            assertNotNull(provider);
            assertNotNull(provider.getShareData());
            assertEquals(expectedTitle, provider.getShareData().title);
            assertEquals(expectedText, provider.getShareData().text);
            assertNull(provider.getShareData().uris);
        }
        assertFalse(
                WebAppLaunchHandler.copyShareDataPermissionsForWebApk(
                        launcherActivity, incomingIntent, new Intent(), WEBAPK_PACKAGE_NAME));
    }

    @Test
    public void testWebApkLaunch_DropsMismatchedTypeExtrasAndNonAllowlistedExtras() {
        registerWebApk(WEBAPK_PACKAGE_NAME, START_URL);

        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        intent.putParcelableArrayListExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                new ArrayList<>(
                        Collections.singletonList(new ComponentName("com.example", "Target"))));
        intent.putExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME, new int[] {1, 2, 3, 4});
        intent.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);
        intent.putExtra(WebappConstants.EXTRA_ICON, "forged_icon");
        intent.putExtra(WebappConstants.EXTRA_DISPLAY_MODE, DisplayMode.FULLSCREEN);

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertEquals(WebappActivity.class.getName(), launchIntent.getComponent().getClassName());
        assertEquals(WEBAPK_PACKAGE_NAME, WebappIntentUtils.getWebApkPackageName(launchIntent));
        assertEquals(START_URL, WebappIntentUtils.getUrl(launchIntent));
        assertFalse(
                launchIntent.hasExtra(
                        WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));
        assertFalse(launchIntent.hasExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME));
        assertFalse(launchIntent.hasExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED));
        assertFalse(launchIntent.hasExtra(WebappConstants.EXTRA_ICON));
        assertFalse(launchIntent.hasExtra(WebappConstants.EXTRA_DISPLAY_MODE));

        BrowserServicesIntentDataProvider provider =
                WebApkIntentDataProviderFactory.create(launchIntent);
        assertNotNull(provider);
        assertTrue(provider.isWebApkActivity());
    }

    @Test
    public void testWebApkShareIntent_DropsInvalidStreamExtrasWithoutCrash() {
        String shareActivityClassName = registerWebApkWithShareTarget();

        Intent singleNonUriIntent =
                WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        singleNonUriIntent.setAction(Intent.ACTION_SEND);
        singleNonUriIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        singleNonUriIntent.putExtra(
                Intent.EXTRA_STREAM, new ComponentName("com.example", "NotAUri"));
        singleNonUriIntent.putExtra(Intent.EXTRA_SUBJECT, "title");
        assertInvalidStreamShareDropped(singleNonUriIntent, "title", null);

        Intent mixedStreamIntent =
                WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        mixedStreamIntent.setAction(Intent.ACTION_SEND_MULTIPLE);
        mixedStreamIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        mixedStreamIntent.putParcelableArrayListExtra(
                Intent.EXTRA_STREAM,
                new ArrayList<>(
                        Arrays.asList(
                                Uri.parse("content://org.chromium.webapk.test/file.jpg"),
                                new ComponentName("com.example", "NotAUri"))));
        mixedStreamIntent.putExtra(Intent.EXTRA_TEXT, "text");
        assertInvalidStreamShareDropped(mixedStreamIntent, null, "text");
    }

    @Test
    public void testWebApkShareIntent_SingleUriStream_StashesVerifiedShareDataAndReadGrant() {
        String shareActivityClassName = registerWebApkWithShareTarget();

        Uri uri = Uri.parse("content://org.chromium.webapk.test/single.jpg");
        Intent intent = WebApkTestHelper.createMinimalWebApkIntent(WEBAPK_PACKAGE_NAME, START_URL);
        intent.setAction(Intent.ACTION_SEND);
        intent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        intent.putExtra(Intent.EXTRA_STREAM, uri);
        intent.putExtra(Intent.EXTRA_SUBJECT, "title");
        intent.putExtra(Intent.EXTRA_TEXT, "text");

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertEquals(
                Collections.singletonList(uri), WebappIntentUtils.safeGetStreamUris(launchIntent));

        ShareData verifiedData = WebAppLaunchHandler.getVerifiedShareDataForTesting(launchIntent);
        assertNotNull(verifiedData);
        assertEquals("title", verifiedData.title);
        assertEquals("text", verifiedData.text);
        assertEquals(Collections.singletonList(uri), verifiedData.uris);
        assertShareUriReadGrants(launchIntent, uri);

        BrowserServicesIntentDataProvider provider =
                WebApkIntentDataProviderFactory.create(launchIntent);
        assertNotNull(provider);
        assertNotNull(provider.getShareData());
        assertEquals(Collections.singletonList(uri), provider.getShareData().uris);
    }

    @Test
    public void testWebappLaunchWithLegacyMac_DropsMismatchedTypeExtrasAndKeepsIconUntrusted() {
        byte[] legacyMac = WebappAuthenticator.getMacForUrl(START_URL);
        assertNotNull(legacyMac);

        Intent intent = new Intent(WebappLauncherActivity.ACTION_START_WEBAPP);
        intent.setPackage(RuntimeEnvironment.getApplication().getPackageName());
        intent.putExtra(WebappConstants.EXTRA_ID, "webapp_id_legacy_mismatch");
        intent.putExtra(WebappConstants.EXTRA_URL, START_URL);
        intent.putExtra(WebappConstants.EXTRA_ICON, "sample_base64_icon");
        intent.putExtra(
                WebappConstants.EXTRA_MAC, Base64.encodeToString(legacyMac, Base64.DEFAULT));
        intent.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);
        intent.putParcelableArrayListExtra(
                WebappConstants.EXTRA_NAME,
                new ArrayList<>(
                        Collections.singletonList(new ComponentName("com.example", "NotAString"))));
        intent.putExtra(WebappConstants.EXTRA_THEME_COLOR, new int[] {1, 2, 3, 4});

        Robolectric.buildActivity(WebappLauncherActivity.class, intent).create();

        Intent launchIntent = getNextStartedActivity();
        assertNotNull(launchIntent);
        assertEquals(WebappActivity.class.getName(), launchIntent.getComponent().getClassName());
        assertEquals(START_URL, WebappIntentUtils.getUrl(launchIntent));
        assertFalse(launchIntent.hasExtra(WebappConstants.EXTRA_NAME));
        assertFalse(launchIntent.hasExtra(WebappConstants.EXTRA_THEME_COLOR));
        assertFalse(launchIntent.hasExtra(WebappConstants.EXTRA_ICON));
        assertFalse(
                IntentUtils.safeGetBooleanExtra(
                        launchIntent, WebappConstants.EXTRA_IS_ICON_TRUSTED, true));
    }

    /** Parcelable that throws during unparceling to test intent sanitization in onCreate. */
    public static class ThrowingParcelable implements Parcelable {
        @Override
        public int describeContents() {
            return 0;
        }

        @Override
        public void writeToParcel(Parcel dest, int flags) {}

        public static final Creator<ThrowingParcelable> CREATOR =
                new Creator<>() {
                    @Override
                    public ThrowingParcelable createFromParcel(Parcel in) {
                        throw new BadParcelableException("Simulated unparcel failure");
                    }

                    @Override
                    public ThrowingParcelable[] newArray(int size) {
                        return new ThrowingParcelable[size];
                    }
                };
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testOnCreate_SanitizesMalformedIncomingIntentWithoutCrash() {
        Intent raw = new Intent(WebappLauncherActivity.ACTION_START_WEBAPP);
        raw.putExtra(WebappConstants.EXTRA_URL, START_URL);
        raw.putExtra("malformed", new ThrowingParcelable());
        Parcel parcel = Parcel.obtain();
        Intent parceled;
        try {
            raw.writeToParcel(parcel, 0);
            parcel.setDataPosition(0);
            parceled = Intent.CREATOR.createFromParcel(parcel);
            parceled.setExtrasClassLoader(WebappLauncherActivityTest.class.getClassLoader());
        } finally {
            parcel.recycle();
        }

        Activity activity =
                Robolectric.buildActivity(WebappLauncherActivity.class, parceled).create().get();
        assertTrue(activity.isFinishing());
        assertNull(getNextStartedActivity());
    }
}
