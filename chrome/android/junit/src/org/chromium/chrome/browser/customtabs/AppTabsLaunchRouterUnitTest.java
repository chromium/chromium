// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;

import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsSessionToken;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowContextImpl;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModelOrchestrator;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;

/** Unit tests for {@link AppTabsLaunchRouter}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
public class AppTabsLaunchRouterUnitTest {
    private static final String CLIENT_PACKAGE = "com.example.client";
    private static final String ACCOUNT_A = "a@example.com";
    private static final String ACCOUNT_B = "b@example.com";

    @Rule public final TemporaryFolder mTempFolder = new TemporaryFolder();

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ActivityManager mActivityManager;

    private Activity mLauncher;
    private @Nullable CustomTabAppTabModelOrchestrator mOrchestrator;

    /** Records requests instead of acting on them. */
    private static class TestCustomTabActivity extends CustomTabActivity {
        private final int mTaskId;
        private boolean mIsMinimized;
        private boolean mDismissed;
        private @Nullable SessionHolder mDismissedSession;
        private boolean mOpenedTabSwitcherForEmbedder;
        private boolean mMoveTaskToBackOnCancel;

        TestCustomTabActivity(int taskId) {
            mTaskId = taskId;
        }

        @Override
        public int getTaskId() {
            return mTaskId;
        }

        @Override
        boolean dismissIfMinimized(@Nullable SessionHolder incomingSession) {
            mDismissed = mIsMinimized;
            mDismissedSession = incomingSession;
            return mIsMinimized;
        }

        @Override
        public void openTabSwitcherForEmbedder(boolean moveTaskToBackOnCancel) {
            mOpenedTabSwitcherForEmbedder = true;
            mMoveTaskToBackOnCancel = moveTaskToBackOnCancel;
        }
    }

    @Before
    public void setUp() throws Exception {
        TabStateDirectory.setBaseStateDirectoryForTests(mTempFolder.newFolder("tabs"));
        mLauncher = Robolectric.buildActivity(Activity.class).get();
        ShadowContextImpl shadowContext = Shadow.extract(mLauncher.getBaseContext());
        shadowContext.setSystemService(Context.ACTIVITY_SERVICE, mActivityManager);
    }

    @After
    public void tearDown() {
        if (mOrchestrator != null && !mOrchestrator.isDestroyedForTesting()) {
            mOrchestrator.destroy();
        }
    }

    private TestCustomTabActivity registerLiveCustomTab(int taskId) {
        TestCustomTabActivity customTab = new TestCustomTabActivity(taskId);
        mOrchestrator =
                CustomTabAppTabModelOrchestrator.getOrCreate(customTab, CLIENT_PACKAGE, ACCOUNT_A);
        return customTab;
    }

    /** A Tab Switcher launch from {@link #CLIENT_PACKAGE}, as verified by the dispatcher. */
    private static Intent createTabSwitcherIntent(String accountId) {
        Intent intent =
                new CustomTabsIntent.Builder().build().intent.setData(Uri.parse("about:blank"));
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, accountId);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, CLIENT_PACKAGE);
        return intent;
    }

    private int otherTaskId() {
        return mLauncher.getTaskId() + 1;
    }

    @Test
    public void testNotTabSwitcherLaunch_returnsFalse() {
        TestCustomTabActivity customTab = registerLiveCustomTab(otherTaskId());
        Intent intent = createTabSwitcherIntent(ACCOUNT_A);
        intent.removeExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER);

        assertFalse(AppTabsLaunchRouter.maybeOpenTabSwitcherInLiveCustomTab(mLauncher, intent));
        assertFalse(customTab.mOpenedTabSwitcherForEmbedder);
    }

    @Test
    public void testLiveCustomTabInOtherTask_opensSwitcherInIt() {
        TestCustomTabActivity customTab = registerLiveCustomTab(otherTaskId());

        assertTrue(
                AppTabsLaunchRouter.maybeOpenTabSwitcherInLiveCustomTab(
                        mLauncher, createTabSwitcherIntent(ACCOUNT_A)));
        verify(mActivityManager).moveTaskToFront(customTab.getTaskId(), 0);
        assertTrue(customTab.mOpenedTabSwitcherForEmbedder);
        assertTrue(customTab.mMoveTaskToBackOnCancel);
    }

    @Test
    public void testOtherAccount_returnsFalse() {
        TestCustomTabActivity customTab = registerLiveCustomTab(otherTaskId());

        assertFalse(
                AppTabsLaunchRouter.maybeOpenTabSwitcherInLiveCustomTab(
                        mLauncher, createTabSwitcherIntent(ACCOUNT_B)));
        assertFalse(customTab.mOpenedTabSwitcherForEmbedder);
    }

    @Test
    public void testCustomTabInLauncherTask_returnsFalse() {
        TestCustomTabActivity customTab = registerLiveCustomTab(mLauncher.getTaskId());

        assertFalse(
                AppTabsLaunchRouter.maybeOpenTabSwitcherInLiveCustomTab(
                        mLauncher, createTabSwitcherIntent(ACCOUNT_A)));
        assertFalse(customTab.mOpenedTabSwitcherForEmbedder);
        verify(mActivityManager, never()).moveTaskToFront(anyInt(), anyInt());
    }

    @Test
    public void testMinimizedCustomTab_dismissedAndReturnsFalse() {
        TestCustomTabActivity customTab = registerLiveCustomTab(otherTaskId());
        customTab.mIsMinimized = true;

        assertFalse(
                AppTabsLaunchRouter.maybeOpenTabSwitcherInLiveCustomTab(
                        mLauncher, createTabSwitcherIntent(ACCOUNT_A)));
        assertTrue(customTab.mDismissed);
        assertFalse(customTab.mOpenedTabSwitcherForEmbedder);
    }

    @Test
    public void testMinimizedCustomTab_forwardsIncomingSession() {
        TestCustomTabActivity customTab = registerLiveCustomTab(otherTaskId());
        customTab.mIsMinimized = true;
        SessionHolder session =
                SessionHolder.of(CustomTabsSessionToken.createMockSessionTokenForTesting());

        assertFalse(AppTabsLaunchRouter.openTabSwitcherIn(mLauncher, customTab, session));
        assertTrue(customTab.mDismissed);
        assertEquals(session, customTab.mDismissedSession);
        assertFalse(customTab.mOpenedTabSwitcherForEmbedder);
    }

    @Test
    public void testNoLiveCustomTab_returnsFalse() {
        assertFalse(AppTabsLaunchRouter.openTabSwitcherIn(mLauncher, null, null));
    }
}
