// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertNotNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.fonts.FontStyle;
import android.net.Uri;
import android.os.Build.VERSION_CODES;
import android.os.Bundle;
import android.os.SystemClock;
import android.provider.Browser;

import androidx.annotation.RequiresApi;
import androidx.appcompat.app.AppCompatDelegate;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.runner.lifecycle.Stage;

import com.google.common.collect.Lists;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.ArgumentMatchers;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.GarbageCollectionTestUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.Token;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.app.appmenu.AppMenuPropertiesDelegateImpl;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.device.DeviceClassManager;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.incognito.IncognitoWindowNightModeStateProvider;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.night_mode.NightModeStateProvider;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.ChromeTabCreator;
import org.chromium.chrome.browser.tabmodel.MismatchedIndicesHandler;
import org.chromium.chrome.browser.tabmodel.MultiTabMetadata;
import org.chromium.chrome.browser.tabmodel.RedirectTabCreator;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorImpl;
import org.chromium.chrome.browser.tabstrip.StripVisibilityState;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.chrome.browser.url_constants.UrlOverrideUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeApplicationTestUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicInteger;

/** Instrumentation tests for ChromeTabbedActivity. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@Batch(Batch.PER_CLASS)
public class ChromeTabbedActivityTest {
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.fromRawToken(new Token(2L, 2L));
    private static final String TAB_GROUP_TITLE = "Regrouped tabs";
    private static final ArrayList<Map.Entry<Integer, String>> TAB_IDS_TO_URLS =
            new ArrayList<>(
                    List.of(
                            Map.entry(1, "https://www.amazon.com/"),
                            Map.entry(2, "https://www.youtube.com/"),
                            Map.entry(3, "https://www.facebook.com/")));
    private static final String FILE_PATH = "/chrome/test/data/android/test.html";
    private static final int TEST_SESSION_ID = 42;

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabWindowManager mMockTabWindowManager;
    @Mock private TabModelSelectorImpl mMockHeadlessSelector;
    @Mock private TabModel mMockNormalModel;
    @Mock private TabModel mMockIncognitoModel;
    @Mock private Tab mMockTab;
    private ChromeTabbedActivity mActivity;
    private WebPageStation mPage;

    @Before
    public void setUp() {
        mPage = mActivityTestRule.startOnBlankPage();
        mActivity = mPage.getActivity();
        assertNotNull(mActivity);

        // Generic stubbing for restore tab tests.
        when(mMockTabWindowManager.requestSelectorWithoutActivity(anyInt(), any()))
                .thenReturn(mMockHeadlessSelector);
        when(mMockTabWindowManager.getTabModelSelectorById(eq(2)))
                .thenReturn(mMockHeadlessSelector);
        int activeWindowId = mActivity.getWindowId();
        when(mMockTabWindowManager.getTabModelSelectorById(eq(activeWindowId)))
                .thenReturn(mActivity.getTabModelSelector());
        when(mMockHeadlessSelector.getModel(false)).thenReturn(mMockNormalModel);
        when(mMockHeadlessSelector.getModel(true)).thenReturn(mMockIncognitoModel);
        when(mMockHeadlessSelector.moveTabToWindow(any(), any(), anyInt())).thenReturn(true);

        when(mMockNormalModel.getTabById(TEST_SESSION_ID)).thenReturn(mMockTab);
        when(mMockIncognitoModel.getTabById(TEST_SESSION_ID)).thenReturn(null);
        when(mMockTab.getId()).thenReturn(TEST_SESSION_ID);
    }

    @After
    public void tearDown() {
        if (ApplicationStatus.getStateForActivity(mActivity) != ActivityState.DESTROYED) {
            ModalDialogManager modalDialogManager = mActivity.getModalDialogManager();
            if (modalDialogManager != null) {
                ThreadUtils.runOnUiThreadBlocking(
                        () -> modalDialogManager.dismissAllDialogs(DialogDismissalCause.UNKNOWN));
            }
        }
    }

    /**
     * Verifies that the front tab receives the hide() call when the activity is stopped (hidden);
     * and that it receives the show() call when the activity is started again. This is a regression
     * test for http://crbug.com/40341526 .
     */
    @Test
    @MediumTest
    @DisabledTest(message = "https://crbug.com/40854746")
    public void testTabVisibility() {
        // Create two tabs - tab[0] in the foreground and tab[1] in the background.
        final Tab[] tabs = new Tab[2];
        mActivityTestRule.getTestServer(); // Triggers the lazy initialization of the test server.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Foreground tab.
                    ChromeTabCreator tabCreator = mActivity.getCurrentTabCreator();
                    tabs[0] =
                            tabCreator.createNewTab(
                                    new LoadUrlParams(
                                            mActivityTestRule.getTestServer().getURL(FILE_PATH)),
                                    TabLaunchType.FROM_CHROME_UI,
                                    null);
                    // Background tab.
                    tabs[1] =
                            tabCreator.createNewTab(
                                    new LoadUrlParams(
                                            mActivityTestRule.getTestServer().getURL(FILE_PATH)),
                                    TabLaunchType.FROM_LONGPRESS_BACKGROUND,
                                    null);
                });

        // Verify that the front tab is in the 'visible' state.
        Assert.assertFalse(tabs[0].isHidden());
        Assert.assertTrue(tabs[1].isHidden());

        // Fake sending the activity to background.
        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onPause());
        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onStop());
        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onWindowFocusChanged(false));
        // Verify that both Tabs are hidden.
        Assert.assertTrue(tabs[0].isHidden());
        Assert.assertTrue(tabs[1].isHidden());

        // Fake bringing the activity back to foreground.
        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onWindowFocusChanged(true));
        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onStart());
        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onResume());
        // Verify that the front tab is in the 'visible' state.
        Assert.assertFalse(tabs[0].isHidden());
        Assert.assertTrue(tabs[1].isHidden());
    }

    @Test
    @SmallTest
    public void testTabAnimationsCorrectlyEnabled() {
        boolean animationsEnabled =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.getLayoutManager().animationsEnabled());
        Assert.assertEquals(animationsEnabled, DeviceClassManager.enableAnimations());
    }

    @Test
    @MediumTest
    public void testMultiUrlIntent() {
        Intent viewIntent =
                new Intent(
                        Intent.ACTION_VIEW,
                        Uri.parse(mActivityTestRule.getTestServer().getURL("/first")));
        viewIntent.putExtra(
                Browser.EXTRA_APPLICATION_ID, mActivity.getApplicationContext().getPackageName());
        viewIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        viewIntent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_TYPE, PageTransition.AUTO_BOOKMARK);
        viewIntent.putExtra(Browser.EXTRA_CREATE_NEW_TAB, true);
        viewIntent.setClass(mActivity, ChromeLauncherActivity.class);
        ArrayList<String> extraUrls =
                Lists.newArrayList(
                        mActivityTestRule.getTestServer().getURL("/second"),
                        mActivityTestRule.getTestServer().getURL("/third"));
        viewIntent.putExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS, extraUrls);
        IntentUtils.addTrustedIntentExtras(viewIntent);

        mActivity.getApplicationContext().startActivity(viewIntent);
        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(4));
                    Criteria.checkThat(
                            tabModel.getTabAt(1).getUrl().getSpec(), Matchers.endsWith("first"));
                    Criteria.checkThat(
                            tabModel.getTabAt(2).getUrl().getSpec(), Matchers.endsWith("second"));
                    Criteria.checkThat(
                            tabModel.getTabAt(3).getUrl().getSpec(), Matchers.endsWith("third"));
                });

        // Keep the initial blank tab open so closing tabs does not finish the batched activity.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    tabModel.getTabRemover()
                            .forceCloseTabs(
                                    TabClosureParams.closeTabs(
                                                    List.of(
                                                            tabModel.getTabAt(1),
                                                            tabModel.getTabAt(2),
                                                            tabModel.getTabAt(3)))
                                            .allowUndo(false)
                                            .build());
                });

        viewIntent.putExtra(BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, true);
        mActivity.getApplicationContext().startActivity(viewIntent);
        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(4));
                    Tab firstTab = tabModel.getTabAt(1);
                    Tab secondTab = tabModel.getTabAt(2);
                    Tab thirdTab = tabModel.getTabAt(3);
                    Criteria.checkThat(firstTab.getUrl().getSpec(), Matchers.endsWith("first"));
                    Criteria.checkThat(secondTab.getUrl().getSpec(), Matchers.endsWith("second"));
                    Criteria.checkThat(thirdTab.getUrl().getSpec(), Matchers.endsWith("third"));
                    TabGroupId groupId = firstTab.getTabGroupId();
                    Criteria.checkThat(groupId, Matchers.notNullValue());
                    Criteria.checkThat(secondTab.getTabGroupId(), Matchers.is(groupId));
                    Criteria.checkThat(thirdTab.getTabGroupId(), Matchers.is(groupId));
                    Criteria.checkThat(tabModel.getTabAt(0).getTabGroupId(), Matchers.nullValue());
                });
    }

    @Test
    @MediumTest
    public void testSingleTabGroupWithoutMetadataIntent() {
        testTabGroupIntentWithoutMetadata(/* isSingleTab= */ true, "Single Tab Group");
    }

    @Test
    @MediumTest
    public void testMultipleTabGroupWithoutMetadataIntent() {
        testTabGroupIntentWithoutMetadata(/* isSingleTab= */ false, "Multiple Tab Group");
    }

    private void testTabGroupIntentWithoutMetadata(boolean isSingleTab, String expectedTitle) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(JUnitTestGURLs.URL_1.getSpec()));
        intent.addCategory(Intent.CATEGORY_BROWSABLE);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        intent.setClass(mActivity, ChromeTabbedActivity.class);
        IntentHandler.setTabLaunchType(intent, TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND);
        if (expectedTitle != null) {
            intent.putExtra(BrowserIntentUtils.EXTRA_TAB_GROUP_TITLE, expectedTitle);
        }
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_ADDITIONAL_URLS_IN_TAB_GROUP, true);

        if (!isSingleTab) {
            ArrayList<String> extraUrls =
                    Lists.newArrayList(
                            JUnitTestGURLs.URL_2.getSpec(), JUnitTestGURLs.URL_3.getSpec());
            intent.putExtra(BrowserIntentUtils.EXTRA_ADDITIONAL_URLS, extraUrls);
        }
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(intent));

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Tab targetTab = null;
                    for (int i = 0; i < tabModel.getCount(); i++) {
                        Tab tab = tabModel.getTabAt(i);
                        if (tab.getUrl().getSpec().equals(JUnitTestGURLs.URL_1.getSpec())) {
                            targetTab = tab;
                            break;
                        }
                    }
                    Assert.assertNotNull("Tab with URL_1 not found", targetTab);

                    TabGroupId groupId = targetTab.getTabGroupId();
                    Assert.assertNotNull("Tab should be in a group", groupId);

                    if (expectedTitle != null) {
                        Assert.assertEquals(expectedTitle, tabModel.getTabGroupTitle(groupId));
                    }
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testTabGroupIntent_collapseGroup() {
        testTabGroupIntent(/* shouldApplyCollapse= */ true);
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testTabGroupIntent_skipCollapseWhenStripHidden() {
        // Hide tab strip.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivity
                            .getLayoutManager()
                            .getStripLayoutHelperManager()
                            .setStripVisibilityState(
                                    StripVisibilityState.HIDDEN_BY_FADE, /* clear= */ false);
                });

        // Collapse group should be skipped when strip is hidden.
        testTabGroupIntent(/* shouldApplyCollapse= */ false);
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testTabGroupIntent_EmptyList() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.setClass(mActivity, ChromeTabbedActivity.class);
        TabGroupMetadata metadata =
                new TabGroupMetadata(
                        /* selectedTabId= */ 1,
                        /* sourceWindowId= */ 1,
                        TAB_GROUP_ID,
                        /* tabIdsToUrls= */ new ArrayList<>(),
                        /* tabGroupColor= */ 0,
                        TAB_GROUP_TITLE,
                        /* mhtmlTabTitle= */ null,
                        /* tabGroupCollapsed= */ true,
                        /* isIncognito= */ false);
        IntentHandler.setTabGroupMetadata(intent, metadata);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(intent));

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount.get()));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @RequiresRestart("Spawns and destroys a temporary ChromeTabbedActivity instance")
    public void testExplicitViewIntent_OpensInExistingLiveActivity() {
        int initialWindowCount = MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY);
        Intent intent =
                new Intent(Intent.ACTION_VIEW, Uri.parse(JUnitTestGURLs.EXAMPLE_URL.getSpec()));
        intent.addCategory(Intent.CATEGORY_BROWSABLE);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        intent.setClass(mActivity, ChromeTabbedActivity.class);

        // The newly created ChromeTabbedActivity (created via #startActivity()) should be
        // destroyed, and the intent should be launched in the existing ChromeTabbedActivity.
        ApplicationTestUtils.waitForActivityWithClass(
                ChromeTabbedActivity.class,
                Stage.DESTROYED,
                () -> mActivity.getApplicationContext().startActivity(intent));

        Assert.assertEquals(
                "No new window should be opened.",
                initialWindowCount,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));
        // A new tab should be opened in the existing ChromeTabbedActivity.
        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(2));
                });
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @MinAndroidSdkLevel(
            value = VERSION_CODES.S,
            reason = "Multi-instance singleInstancePerTask requires API 31+")
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
    @RequiresRestart("Recreates a secondary-profile ChromeTabbedActivity")
    @DisabledTest(message = "crbug.com/565217500: Recreated window loses secondary profile.")
    public void testExternalViewIntent_PreservesSecondaryProfileOnRecreate() {
        Profile firstProfile = mPage.getOriginalProfile();
        RegularNewTabPageStation secondWindow = mPage.openNewWindowInNewProfileFast("Secondary");
        ChromeTabbedActivity secondActivity = secondWindow.getActivity();
        Profile secondProfile = secondWindow.getOriginalProfile();
        CriteriaHelper.pollUiThread(
                () ->
                        secondActivity.getWindow().getDecorView().hasWindowFocus()
                                && !mActivity.getWindow().getDecorView().hasWindowFocus());

        String url = mActivityTestRule.getTestServer().getURL(FILE_PATH);
        Intent viewIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
        viewIntent.setClass(mActivity, ChromeLauncherActivity.class);
        viewIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        secondWindow.startActivityTo(viewIntent).reach(WebPageStation.at(url).inNewTab());

        // Bring Window 1 to front so Window 2 does not re-activate its profile via
        // onTopResumedActivityChangedWithNative() before recreation.
        mPage.bringWindowToFront();
        ThreadUtils.runOnUiThreadBlocking(() -> ProfileManager.onProfileActivated(firstProfile));

        // Wait for Stage.CREATED rather than Stage.RESUMED since Window 2 may be STOPPED behind
        // Window 1 (e.g. on API 31 or maximized desktop); the ProfileProvider supplier is
        // initialized during onCreate().
        ChromeTabbedActivity recreatedSecond =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class, Stage.CREATED, secondActivity::recreate);
        CriteriaHelper.pollUiThread(
                () -> recreatedSecond.getProfileProviderSupplier().get() != null);
        Assert.assertEquals(
                "Recreated secondary-profile window should keep its profile.",
                secondProfile,
                ThreadUtils.runOnUiThreadBlocking(recreatedSecond::getOriginalProfile));
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @RequiresRestart("Destroys tab persistent store early on an activity instance")
    public void testHandleMismatchedIndices_ActivityFinishing() {
        // Create two new ChromeTabbedActivity's.
        ChromeTabbedActivity activity1 = createActivityForMismatchedIndicesTest();
        ChromeTabbedActivity activity2 = createActivityForMismatchedIndicesTest();
        MismatchedIndicesHandler handler2 = activity2.getMismatchedIndicesHandlerForTesting();

        // Assume that activity1 is going to finish().
        activity1.finish();

        // Trigger mismatched indices handling, this should destroy activity1's tab persistent store
        // instance.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        handler2.handleMismatchedIndices(
                                activity1,
                                /* isActivityInAppTasks= */ true,
                                /* isActivityInSameTask= */ false));
        Assert.assertTrue(
                "Boolean |mTabPersistentStoreDestroyedEarly| should be true.",
                activity1
                        .getTabModelOrchestratorSupplier()
                        .get()
                        .getTabPersistentStoreDestroyedEarlyForTesting());
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @RequiresRestart("Destroys tab persistent store early on an activity instance")
    public void testHandleMismatchedIndices_ActivityInSameTask() {
        // Create two new ChromeTabbedActivity's.
        ChromeTabbedActivity activity1 = createActivityForMismatchedIndicesTest();
        ChromeTabbedActivity activity2 = createActivityForMismatchedIndicesTest();
        MismatchedIndicesHandler handler2 = activity2.getMismatchedIndicesHandlerForTesting();

        // Trigger mismatched indices handling assuming that activity1 and activity2 are in the same
        // task, this should destroy activity1's tab persistent store instance.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        handler2.handleMismatchedIndices(
                                activity1,
                                /* isActivityInAppTasks= */ true,
                                /* isActivityInSameTask= */ true));
        Assert.assertTrue(
                "Boolean |mTabPersistentStoreDestroyedEarly| should be true.",
                activity1
                        .getTabModelOrchestratorSupplier()
                        .get()
                        .getTabPersistentStoreDestroyedEarlyForTesting());

        // activity1 should be subsequently destroyed.
        ApplicationTestUtils.waitForActivityState(activity1, Stage.DESTROYED);
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @RequiresRestart("Destroys tab persistent store early on an activity instance")
    public void testHandleMismatchedIndices_ActivityNotInAppTasks() {
        // Create two new ChromeTabbedActivity's.
        ChromeTabbedActivity activity1 = createActivityForMismatchedIndicesTest();
        ChromeTabbedActivity activity2 = createActivityForMismatchedIndicesTest();
        MismatchedIndicesHandler handler2 = activity2.getMismatchedIndicesHandlerForTesting();

        // Trigger mismatched indices handling assuming that activity1 is not in AppTasks, this
        // should destroy activity1's tab persistent store instance.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        handler2.handleMismatchedIndices(
                                activity1,
                                /* isActivityInAppTasks= */ false,
                                /* isActivityInSameTask= */ false));
        Assert.assertTrue(
                "Boolean |mTabPersistentStoreDestroyedEarly| should be true.",
                activity1
                        .getTabModelOrchestratorSupplier()
                        .get()
                        .getTabPersistentStoreDestroyedEarlyForTesting());

        // activity1 should be subsequently destroyed.
        ApplicationTestUtils.waitForActivityState(activity1, Stage.DESTROYED);
    }

    private ChromeTabbedActivity createActivityForMismatchedIndicesTest() {
        // Launch a new ChromeTabbedActivity intent with the FLAG_ACTIVITY_MULTIPLE_TASK set to
        // ensure that a new activity is created. Note that generally our logs indicate
        // FLAG_ACTIVITY_MULTIPLE_TASK is not set on incoming intents, however, this is generally
        // the only way to get new ChromeTabbedActivity's in a non-error case.
        Intent intent = new Intent(Intent.ACTION_MAIN);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        intent.setClass(mActivity, ChromeTabbedActivity.class);

        return ApplicationTestUtils.waitForActivityWithClass(
                ChromeTabbedActivity.class,
                Stage.CREATED,
                () -> mActivity.getApplicationContext().startActivity(intent));
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testNewRegularTab_SameWindow() {
        mActivityTestRule.getTestServer(); // Triggers the lazy initialization of the test server.
        ChromeTabCreator tabCreatorRegular = mActivity.getTabCreator(false);
        Assert.assertFalse(tabCreatorRegular instanceof RedirectTabCreator);

        LoadUrlParams param =
                new LoadUrlParams(mActivityTestRule.getTestServer().getURL(FILE_PATH));
        Tab tab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return tabCreatorRegular.createNewTab(
                                    param, TabLaunchType.FROM_CHROME_UI, null);
                        });
        Assert.assertNotNull(tab);
        AtomicInteger regularTabCount = new AtomicInteger();
        AtomicInteger incognitoTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    regularTabCount.set(
                            mActivity
                                    .getTabModelSelector()
                                    .getModel(false)
                                    .getTabCountSupplier()
                                    .get());
                    incognitoTabCount.set(
                            mActivity
                                    .getTabModelSelector()
                                    .getModel(true)
                                    .getTabCountSupplier()
                                    .get());
                });
        Assert.assertEquals(2, regularTabCount.get());
        Assert.assertEquals(0, incognitoTabCount.get());
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction({
        DeviceFormFactor.TABLET_OR_DESKTOP,
        DeviceRestriction.RESTRICTION_TYPE_NON_AUTO,
        DeviceRestriction.RESTRICTION_TYPE_NON_FOLDABLE
    })
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    @RequiresRestart("Spawns a new incognito window via RedirectTabCreator")
    public void testNewIncognitoTab_NewWindow() {
        mActivityTestRule.getTestServer(); // Triggers the lazy initialization of the test server.
        ChromeTabCreator tabCreatorIncognito = mActivity.getTabCreator(true);
        Assert.assertTrue(tabCreatorIncognito instanceof RedirectTabCreator);

        LoadUrlParams param =
                new LoadUrlParams(mActivityTestRule.getTestServer().getURL(FILE_PATH));
        Tab tab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return tabCreatorIncognito.createNewTab(
                                    param, TabLaunchType.FROM_CHROME_UI, null);
                        });
        Assert.assertNull(tab);
        AtomicInteger regularTabCount = new AtomicInteger();
        AtomicInteger incognitoTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    regularTabCount.set(
                            mActivity
                                    .getTabModelSelector()
                                    .getModel(false)
                                    .getTabCountSupplier()
                                    .get());
                    incognitoTabCount.set(
                            mActivity
                                    .getTabModelSelector()
                                    .getModel(true)
                                    .getTabCountSupplier()
                                    .get());
                });
        Assert.assertEquals(1, regularTabCount.get());
        Assert.assertEquals(0, incognitoTabCount.get());
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testNewIncognitoTab_SameWindow() {
        mActivityTestRule.getTestServer(); // Triggers the lazy initialization of the test server.
        ChromeTabCreator tabCreatorIncognito = mActivity.getTabCreator(true);
        Assert.assertFalse(tabCreatorIncognito instanceof RedirectTabCreator);

        LoadUrlParams param =
                new LoadUrlParams(mActivityTestRule.getTestServer().getURL(FILE_PATH));
        Tab tab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return tabCreatorIncognito.createNewTab(
                                    param, TabLaunchType.FROM_CHROME_UI, null);
                        });
        Assert.assertNotNull(tab);
        AtomicInteger regularTabCount = new AtomicInteger();
        AtomicInteger incognitoTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    regularTabCount.set(
                            mActivity
                                    .getTabModelSelector()
                                    .getModel(false)
                                    .getTabCountSupplier()
                                    .get());
                    incognitoTabCount.set(
                            mActivity
                                    .getTabModelSelector()
                                    .getModel(true)
                                    .getTabCountSupplier()
                                    .get());
                });
        Assert.assertEquals(1, regularTabCount.get());
        Assert.assertEquals(1, incognitoTabCount.get());
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testSingleTabReparentingIntent_PinnedTab() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent reparentingIntent = new Intent(Intent.ACTION_VIEW);
        reparentingIntent.setClass(mActivity, ChromeTabbedActivity.class);
        reparentingIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        reparentingIntent.setData(Uri.parse(JUnitTestGURLs.URL_1.getSpec()));
        IntentHandler.setTabId(reparentingIntent, 101);
        IntentHandler.setPinnedState(reparentingIntent, true);
        IntentUtils.addTrustedIntentExtras(reparentingIntent);

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(reparentingIntent));

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(
                            "A new tab should be created.",
                            tabModel.getCount(),
                            Matchers.is(initialTabCount.get() + 1));
                    // Pinned tabs are added to the start of the tab model.
                    Tab tab = tabModel.getTabAt(initialTabCount.get() - 1);
                    Criteria.checkThat(
                            "The URL of the new tab should be correct.",
                            tab.getUrl().getSpec(),
                            Matchers.is(JUnitTestGURLs.URL_1.getSpec()));
                    Criteria.checkThat(
                            "The new tab should be pinned.", tab.getIsPinned(), Matchers.is(true));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @RequiresApi(VERSION_CODES.S)
    @RequiresRestart("Recreates the ChromeTabbedActivity")
    public void testFontWeightAdjustmentChange_ReparentsTabs() {
        Tab tab = ThreadUtils.runOnUiThreadBlocking(mActivity::getActivityTab);
        Configuration newConfig =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> new Configuration(mActivity.getSavedConfigurationForTesting()));
        // Simulate toggling the OS "Bold text" accessibility setting.
        int boldAdjustment = FontStyle.FONT_WEIGHT_BOLD - FontStyle.FONT_WEIGHT_NORMAL;
        newConfig.fontWeightAdjustment =
                newConfig.fontWeightAdjustment == boldAdjustment ? 0 : boldAdjustment;

        ChromeTabbedActivity newActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.RESUMED,
                        () -> mActivity.onConfigurationChanged(newConfig));
        mActivityTestRule.getActivityTestRule().setActivity(newActivity);

        Assert.assertNotSame("Activity must be recreated", mActivity, newActivity);
        ApplicationTestUtils.waitForActivityState(mActivity, Stage.DESTROYED);
        mActivity = newActivity;
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Tab instance must be reparented, not restored",
                            newActivity
                                    .getTabModelSelector()
                                    .getModel(false)
                                    .getTabById(tab.getId()),
                            Matchers.sameInstance(tab));
                });
    }

    @Test
    @MediumTest
    // Intentionally not batched due to recreating activity.
    @RequiresRestart
    @DisabledTest(
            message = "crbug.com/40754249 This doesn't work with FeedV2 and crbug.com/40136142")
    public void testActivityCanBeGarbageCollectedAfterFinished() {
        WeakReference<ChromeTabbedActivity> activityRef =
                new WeakReference<>(mActivityTestRule.getActivity());

        ChromeTabbedActivity activity =
                ApplicationTestUtils.recreateActivity(mActivityTestRule.getActivity());
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();

        mActivityTestRule.getActivityTestRule().setActivity(activity);

        CriteriaHelper.pollUiThread(
                () -> GarbageCollectionTestUtils.canBeGarbageCollected(activityRef));
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testBackShouldCloseTab() {
        mActivityTestRule.getTestServer(); // Triggers the lazy initialization of the test server.
        Tab tab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeTabCreator tabCreator = mActivity.getCurrentTabCreator();
                            return tabCreator.createNewTab(
                                    new LoadUrlParams(
                                            mActivityTestRule.getTestServer().getURL(FILE_PATH)),
                                    TabLaunchType.FROM_LINK,
                                    null);
                        });
        boolean ret =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity.backShouldCloseTab(tab);
                        });
        Assert.assertTrue(ret);
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testBackShouldCloseTab_FromChromeUIWithParent() {
        mActivityTestRule.getTestServer();
        Tab tabWithParent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeTabCreator tabCreator = mActivity.getCurrentTabCreator();
                            return tabCreator.createNewTab(
                                    new LoadUrlParams("about:blank"),
                                    TabLaunchType.FROM_CHROME_UI,
                                    mActivity.getActivityTab());
                        });
        boolean retWithParent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.backShouldCloseTab(tabWithParent));
        Assert.assertTrue(retWithParent);

        Tab tabNoParent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeTabCreator tabCreator = mActivity.getCurrentTabCreator();
                            return tabCreator.createNewTab(
                                    new LoadUrlParams("about:blank"),
                                    TabLaunchType.FROM_CHROME_UI,
                                    null);
                        });
        boolean retNoParent =
                ThreadUtils.runOnUiThreadBlocking(() -> mActivity.backShouldCloseTab(tabNoParent));
        Assert.assertFalse(retNoParent);
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    @EnableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SWITCH_TO_PARENT_ON_BACK)
    public void testBackShouldCloseTab_FromSyncBackground() {
        Tab tabWithParent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeTabCreator tabCreator = mActivity.getCurrentTabCreator();
                            return tabCreator.createNewTab(
                                    new LoadUrlParams("about:blank"),
                                    TabLaunchType.FROM_SYNC_BACKGROUND,
                                    mActivity.getActivityTab());
                        });
        boolean retWithParent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.backShouldCloseTab(tabWithParent));
        Assert.assertTrue(retWithParent);

        Tab tabNoParent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeTabCreator tabCreator = mActivity.getCurrentTabCreator();
                            return tabCreator.createNewTab(
                                    new LoadUrlParams("about:blank"),
                                    TabLaunchType.FROM_SYNC_BACKGROUND,
                                    null);
                        });
        boolean retNoParent =
                ThreadUtils.runOnUiThreadBlocking(() -> mActivity.backShouldCloseTab(tabNoParent));
        Assert.assertFalse(retNoParent);
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    @DisableFeatures(ChromeFeatureList.SEND_TAB_TO_SELF_SWITCH_TO_PARENT_ON_BACK)
    public void testBackShouldCloseTab_FromSyncBackground_FeatureDisabled() {
        Tab tabWithParent =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeTabCreator tabCreator = mActivity.getCurrentTabCreator();
                            return tabCreator.createNewTab(
                                    new LoadUrlParams("about:blank"),
                                    TabLaunchType.FROM_SYNC_BACKGROUND,
                                    mActivity.getActivityTab());
                        });
        // With the feature disabled, received tabs keep the pre-existing behavior of minimizing
        // the app rather than closing.
        Assert.assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.backShouldCloseTab(tabWithParent)));
    }

    @Test
    @MediumTest
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testBackShouldCloseTab_Collaboration() {
        mActivityTestRule.getTestServer(); // Triggers the lazy initialization of the test server.
        Tab tab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeTabCreator tabCreator = mActivity.getCurrentTabCreator();
                            Tab newTab =
                                    tabCreator.createNewTab(
                                            new LoadUrlParams(
                                                    mActivityTestRule
                                                            .getTestServer()
                                                            .getURL(FILE_PATH)),
                                            TabLaunchType.FROM_LINK,
                                            null);
                            TabModel tabModel = mActivity.getTabModelSelector().getModel(false);
                            tabModel.createSingleTabGroup(newTab);
                            return newTab;
                        });

        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = tab.getId();

        String syncId = "sync_id";
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.syncId = syncId;
        savedTabGroup.localId = new LocalTabGroupId(tab.getTabGroupId());
        savedTabGroup.collaborationId = "collaboration_id";
        savedTabGroup.savedTabs = List.of(savedTab);

        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getGroup(syncId)).thenReturn(savedTabGroup);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {syncId});
        when(mTabGroupSyncService.isObservingLocalChanges()).thenReturn(true);

        boolean ret =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity.backShouldCloseTab(tab);
                        });
        Assert.assertFalse(ret);
    }

    private void testTabGroupIntent(boolean shouldApplyCollapse) {
        int initialWindowCount = MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY);
        Intent intent =
                new Intent(Intent.ACTION_VIEW, Uri.parse(JUnitTestGURLs.EXAMPLE_URL.getSpec()));
        intent.addCategory(Intent.CATEGORY_BROWSABLE);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        intent.setClass(mActivity, ChromeTabbedActivity.class);
        IntentHandler.setTabGroupMetadata(intent, createTabGroupMetadata());
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(intent));

        Assert.assertEquals(
                "No new window should be opened.",
                initialWindowCount,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        // An individual tab and 3 grouped tabs should be opened in the existing
        // ChromeTabbedActivity.
        CriteriaHelper.pollUiThread(
                () -> {
                    // Verify 4 tabs opened in tab model.
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(4));

                    // Verify urls of the grouped tabs in reverse order.
                    Criteria.checkThat(
                            tabModel.getTabAt(1).getUrl().getSpec(),
                            Matchers.equalTo(TAB_IDS_TO_URLS.get(2).getValue()));
                    Criteria.checkThat(
                            tabModel.getTabAt(2).getUrl().getSpec(),
                            Matchers.equalTo(TAB_IDS_TO_URLS.get(1).getValue()));
                    Criteria.checkThat(
                            tabModel.getTabAt(3).getUrl().getSpec(),
                            Matchers.equalTo(TAB_IDS_TO_URLS.get(0).getValue()));

                    // Verify the tabs are grouped with the correct tabGroupId.
                    for (int i = 1; i < tabModel.getCount() - 1; i++) {
                        Tab curTab = tabModel.getTabAt(i);
                        Assert.assertEquals(
                                "tabGroupId is incorrect", TAB_GROUP_ID, curTab.getTabGroupId());
                    }

                    // Verify other tab group properties.
                    Assert.assertEquals(TAB_GROUP_TITLE, tabModel.getTabGroupTitle(TAB_GROUP_ID));
                    Assert.assertEquals(0, tabModel.getTabGroupColor(TAB_GROUP_ID));
                    if (shouldApplyCollapse) {
                        Assert.assertTrue(tabModel.getTabGroupCollapsed(TAB_GROUP_ID));
                    } else {
                        Assert.assertFalse(tabModel.getTabGroupCollapsed(TAB_GROUP_ID));
                    }
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMultiUrlReparentingIntent() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent reparentingIntent = new Intent(Intent.ACTION_VIEW);
        reparentingIntent.setClass(mActivity, ChromeTabbedActivity.class);
        reparentingIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        IntentHandler.setMultiTabMetadata(
                reparentingIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(List.of(101, 102)),
                        /* urls= */ new ArrayList<>(
                                List.of(
                                        JUnitTestGURLs.URL_1.getSpec(),
                                        JUnitTestGURLs.URL_2.getSpec())),
                        /* isPinned= */ new boolean[] {false, false},
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(reparentingIntent));

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount.get() + 2));
                    // Tabs are added at the end of the tab model.
                    Criteria.checkThat(
                            tabModel.getTabAt(initialTabCount.get()).getUrl(),
                            Matchers.is(JUnitTestGURLs.URL_1));
                    Criteria.checkThat(
                            tabModel.getTabAt(initialTabCount.get() + 1).getUrl(),
                            Matchers.is(JUnitTestGURLs.URL_2));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMultiUrlReparentingIntent_EmptyList() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent reparentingIntent = new Intent(Intent.ACTION_VIEW);
        reparentingIntent.setClass(mActivity, ChromeTabbedActivity.class);
        reparentingIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        IntentHandler.setMultiTabMetadata(
                reparentingIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(),
                        /* urls= */ new ArrayList<>(),
                        /* isPinned= */ new boolean[0],
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(reparentingIntent));

        // Wait to ensure no new tabs are created.
        SystemClock.sleep(1000);

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount.get()));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMultiUrlReparentingIntent_mismatchedLists() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent reparentingIntent = new Intent(Intent.ACTION_VIEW);
        reparentingIntent.setClass(mActivity, ChromeTabbedActivity.class);
        reparentingIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        // Mismatch: 2 IDs, 1 URL. This should be handled gracefully without crashing.
        IntentHandler.setMultiTabMetadata(
                reparentingIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(List.of(101, 102)),
                        /* urls= */ new ArrayList<>(List.of(JUnitTestGURLs.URL_1.getSpec())),
                        /* isPinned= */ new boolean[] {false, false},
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(reparentingIntent));

        // Wait to ensure no new tabs are created.
        SystemClock.sleep(500);

        // Verify that no new tabs were created due to the malformed intent.
        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(
                            "Tab count should not change for mismatched lists",
                            tabModel.getCount(),
                            Matchers.is(initialTabCount.get()));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.VANILLA_ICE_CREAM)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    @EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    @RequiresRestart("Spawns a new incognito window with customized night mode")
    public void testLaunchIncognitoWindowWithExtras_NightModeDefaultEnabled() {
        // This is Android V+ because overriding night mode requires the intent to be stored
        // by attachBaseContext(), which is not the case for versions below Android V.

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setClass(mActivity, ChromeTabbedActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
        IntentUtils.addTrustedIntentExtras(intent);

        final ChromeTabbedActivity incognitoWindowActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        ChromeTabbedActivity.class,
                        Stage.CREATED,
                        () -> mActivity.getApplicationContext().startActivity(intent));

        // Incognito activity should be in night mode by default.
        NightModeStateProvider incognitoWindowNightModeStateProvider =
                ThreadUtils.runOnUiThreadBlocking(
                        incognitoWindowActivity::createNightModeStateProvider);
        Assert.assertTrue(
                incognitoWindowNightModeStateProvider
                        instanceof IncognitoWindowNightModeStateProvider);
        Assert.assertTrue(incognitoWindowNightModeStateProvider.isInNightMode());
        Assert.assertEquals(
                "AppCompatDelegate should be set to local night mode",
                AppCompatDelegate.MODE_NIGHT_YES,
                incognitoWindowActivity.getDelegate().getLocalNightMode());
    }

    private TabGroupMetadata createTabGroupMetadata() {
        return new TabGroupMetadata(
                /* selectedTabId= */ 1,
                /* sourceWindowId= */ 1,
                TAB_GROUP_ID,
                TAB_IDS_TO_URLS,
                /* tabGroupColor= */ 0,
                TAB_GROUP_TITLE,
                /* mhtmlTabTitle= */ null,
                /* tabGroupCollapsed= */ true,
                /* isIncognito= */ false);
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMultiUrlReparentingIntent_PinnedTabs() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent reparentingIntent = new Intent(Intent.ACTION_VIEW);
        reparentingIntent.setClass(mActivity, ChromeTabbedActivity.class);
        reparentingIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        IntentHandler.setMultiTabMetadata(
                reparentingIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(List.of(101, 102)),
                        /* urls= */ new ArrayList<>(
                                List.of(
                                        JUnitTestGURLs.URL_1.getSpec(),
                                        JUnitTestGURLs.URL_2.getSpec())),
                        /* isPinned= */ new boolean[] {true, false},
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(reparentingIntent));

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount.get() + 2));
                    // A multi-tab intent containing a pinned tab forces all tabs to move to the
                    // front.
                    Tab firstTab = tabModel.getTabAt(initialTabCount.get() - 1);
                    Tab secondTab = tabModel.getTabAt(initialTabCount.get());
                    Criteria.checkThat(firstTab.getUrl(), Matchers.is(JUnitTestGURLs.URL_1));
                    Criteria.checkThat(secondTab.getUrl(), Matchers.is(JUnitTestGURLs.URL_2));
                    Criteria.checkThat(firstTab.getIsPinned(), Matchers.is(true));
                    Criteria.checkThat(secondTab.getIsPinned(), Matchers.is(false));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMaybeLaunchDraggedMultiTabInWindow() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent dragIntent = new Intent(Intent.ACTION_VIEW);
        dragIntent.setClass(mActivity, ChromeTabbedActivity.class);
        dragIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        IntentHandler.setMultiTabMetadata(
                dragIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(List.of(201, 202)),
                        /* urls= */ new ArrayList<>(
                                List.of(
                                        JUnitTestGURLs.URL_1.getSpec(),
                                        JUnitTestGURLs.URL_2.getSpec())),
                        /* isPinned= */ new boolean[] {false, false},
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(dragIntent));

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount.get() + 2));
                    // Tabs are added at the end of the tab model.
                    Criteria.checkThat(
                            tabModel.getTabAt(initialTabCount.get()).getUrl(),
                            Matchers.is(JUnitTestGURLs.URL_1));
                    Criteria.checkThat(
                            tabModel.getTabAt(initialTabCount.get() + 1).getUrl(),
                            Matchers.is(JUnitTestGURLs.URL_2));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMaybeLaunchDraggedMultiTabInWindow_PinnedTabs() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent dragIntent = new Intent(Intent.ACTION_VIEW);
        dragIntent.setClass(mActivity, ChromeTabbedActivity.class);
        dragIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        IntentUtils.setForceIsTrustedIntentForTesting(true);

        IntentHandler.setMultiTabMetadata(
                dragIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(List.of(201, 202)),
                        /* urls= */ new ArrayList<>(
                                List.of(
                                        JUnitTestGURLs.URL_1.getSpec(),
                                        JUnitTestGURLs.URL_2.getSpec())),
                        /* isPinned= */ new boolean[] {true, false},
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(dragIntent));

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount.get() + 2));
                    // A multi-tab intent containing a pinned tab forces all tabs to move to the
                    // front.
                    Tab firstTab = tabModel.getTabAt(initialTabCount.get() - 1);
                    Tab secondTab = tabModel.getTabAt(initialTabCount.get());
                    Criteria.checkThat(firstTab.getUrl(), Matchers.is(JUnitTestGURLs.URL_1));
                    Criteria.checkThat(secondTab.getUrl(), Matchers.is(JUnitTestGURLs.URL_2));
                    Criteria.checkThat(firstTab.getIsPinned(), Matchers.is(true));
                    Criteria.checkThat(secondTab.getIsPinned(), Matchers.is(false));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMaybeLaunchDraggedMultiTabInWindow_EmptyList() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent dragIntent = new Intent(Intent.ACTION_VIEW);
        dragIntent.setClass(mActivity, ChromeTabbedActivity.class);
        dragIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        IntentHandler.setMultiTabMetadata(
                dragIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(),
                        /* urls= */ new ArrayList<>(),
                        /* isPinned= */ new boolean[0],
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(dragIntent));

        // Wait to ensure no new tabs are created.
        SystemClock.sleep(500);

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount.get()));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMaybeLaunchDraggedMultiTabInWindow_mismatchedLists() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent dragIntent = new Intent(Intent.ACTION_VIEW);
        dragIntent.setClass(mActivity, ChromeTabbedActivity.class);
        dragIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        IntentHandler.setMultiTabMetadata(
                dragIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(List.of(201, 202)),
                        /* urls= */ new ArrayList<>(List.of(JUnitTestGURLs.URL_1.getSpec())),
                        /* isPinned= */ new boolean[] {false, false},
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(dragIntent));

        // Wait to ensure no new tabs are created.
        SystemClock.sleep(500);

        // Verify that no new tabs were created due to the malformed intent.
        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(
                            "Tab count should not change for mismatched lists",
                            tabModel.getCount(),
                            Matchers.is(initialTabCount.get()));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testMaybeLaunchDraggedMultiTabInWindow_missingTabsInTabWindowManager() {
        AtomicInteger initialTabCount = new AtomicInteger();
        ThreadUtils.runOnUiThreadBlocking(
                () -> initialTabCount.set(mActivity.getCurrentTabModel().getCount()));

        Intent dragIntent = new Intent(Intent.ACTION_VIEW);
        dragIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        dragIntent.setClass(mActivity, ChromeTabbedActivity.class);
        IntentUtils.setForceIsTrustedIntentForTesting(true);
        dragIntent.putExtra(IntentHandler.EXTRA_DRAGDROP_TAB_WINDOW_ID, 9999);

        // Tab IDs 101, 102 do not exist in window 9999 (TabWindowManager returns null).
        // maybeLaunchDraggedMultiTabInWindow filters out null tabs, detects tabs.isEmpty(), returns
        // false, and falls back to URL reparenting which opens the 2 URLs.
        IntentHandler.setMultiTabMetadata(
                dragIntent,
                MultiTabMetadata.createForTesting(
                        /* tabIds= */ new ArrayList<>(List.of(101, 102)),
                        /* urls= */ new ArrayList<>(
                                List.of(
                                        JUnitTestGURLs.URL_1.getSpec(),
                                        JUnitTestGURLs.URL_2.getSpec())),
                        /* isPinned= */ new boolean[] {false, false},
                        /* isIncognito= */ false));

        ThreadUtils.runOnUiThreadBlocking(() -> mActivity.onNewIntent(dragIntent));

        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount.get() + 2));
                    Criteria.checkThat(
                            tabModel.getTabAt(initialTabCount.get()).getUrl(),
                            Matchers.is(JUnitTestGURLs.URL_1));
                    Criteria.checkThat(
                            tabModel.getTabAt(initialTabCount.get() + 1).getUrl(),
                            Matchers.is(JUnitTestGURLs.URL_2));
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @RequiresRestart("Creates an additional window and manipulates multi-window orchestrator state")
    public void testMoveTabsToOtherWindowAndMerge() {
        // 1. Launch a second ChromeTabbedActivity.
        Intent intent = new Intent(Intent.ACTION_MAIN);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        intent.setClass(mActivity, ChromeTabbedActivity.class);

        final ChromeTabbedActivity activity2 =
                mPage.startActivityTo(intent)
                        .reach(CtaPageStation.newGenericBuilder().inNewWindow())
                        .getActivity();

        MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(true);

        // 2. Create two tabs in the first activity.
        Tab tab1 =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity
                                    .getTabCreator(false)
                                    .createNewTab(
                                            new LoadUrlParams(JUnitTestGURLs.URL_1),
                                            TabLaunchType.FROM_CHROME_UI,
                                            null);
                        });
        Tab tab2 =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return mActivity
                                    .getTabCreator(false)
                                    .createNewTab(
                                            new LoadUrlParams(JUnitTestGURLs.URL_2),
                                            TabLaunchType.FROM_CHROME_UI,
                                            null);
                        });

        // 3. Move tab1 to activity2.
        var multiInstanceOrchestrator = MultiInstanceOrchestratorFactory.getInstance();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        multiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                                activity2.getWindowId(),
                                List.of(tab1),
                                /* destTabIndex= */ TabList.INVALID_TAB_INDEX,
                                /* destGroupTabId= */ TabList.INVALID_TAB_INDEX,
                                /* bringToFront= */ true));

        // 4. Verify tab1 is in activity2.
        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel2 = activity2.getCurrentTabModel();
                    Criteria.checkThat(tabModel2.getCount(), Matchers.is(2)); // 1 blank + tab1
                    Criteria.checkThat(tabModel2.getTabById(tab1.getId()), Matchers.notNullValue());
                });

        // 5. Move tab2 to activity2 and merge with tab1.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        multiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                                activity2.getWindowId(),
                                List.of(tab2),
                                /* destTabIndex= */ TabList.INVALID_TAB_INDEX,
                                /* destGroupTabId= */ tab1.getId(),
                                /* bringToFront= */ true));

        // 6. Verify tab2 is in activity2 and merged with tab1.
        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel2 = activity2.getCurrentTabModel();
                    Criteria.checkThat(
                            tabModel2.getCount(), Matchers.is(3)); // 1 blank + tab1 + tab2
                    Tab movedTab2 = tabModel2.getTabById(tab2.getId());
                    Criteria.checkThat(movedTab2, Matchers.notNullValue());

                    List<Tab> relatedTabs = tabModel2.getRelatedTabList(tab1.getId());
                    Criteria.checkThat(relatedTabs.size(), Matchers.is(2));
                    Criteria.checkThat(
                            relatedTabs,
                            Matchers.hasItems(tabModel2.getTabById(tab1.getId()), movedTab2));
                });
    }

    @Test
    @MediumTest
    public void testCreateNewTabGroupMenu() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Tab tab = mActivity.getActivityTab();
                    Assert.assertNull(tab.getTabGroupId());
                    mActivity.handleCreateNewTabGroupAction(tab);
                });

        // Verify that a tab group was created for the tab.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mActivity.getActivityTab().getTabGroupId(), Matchers.notNullValue());
                });
    }

    @Test
    @MediumTest
    public void testCreateNewTabGroupMenu_TabAlreadyInGroup() {
        TabGroupId initialGroupId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Tab tab = mActivity.getActivityTab();
                            mActivity.getCurrentTabModel().createSingleTabGroup(tab);
                            return tab.getTabGroupId();
                        });
        Assert.assertNotNull(initialGroupId);

        int initialTabCount =
                ThreadUtils.runOnUiThreadBlocking(() -> mActivity.getCurrentTabModel().getCount());

        // Trigger "Create new tab group" action directly.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivity.handleCreateNewTabGroupAction(mActivity.getActivityTab());
                });

        // Verify that a new tab was opened and added to a different tab group.
        CriteriaHelper.pollUiThread(
                () -> {
                    TabModel tabModel = mActivity.getCurrentTabModel();
                    Criteria.checkThat(tabModel.getCount(), Matchers.is(initialTabCount + 1));

                    Tab newTab = tabModel.getTabAt(tabModel.getCount() - 1);
                    Criteria.checkThat(newTab.getTabGroupId(), Matchers.notNullValue());
                    Criteria.checkThat(
                            newTab.getTabGroupId(), Matchers.not(Matchers.equalTo(initialGroupId)));
                });
    }

    @Test
    @MediumTest
    @RequiresRestart(
            "TabWindowManagerSingleton.setTabWindowManagerForTesting() resets the singleton to null"
                    + " on teardown, orphaning the shared ChromeTabbedActivity from the"
                    + " TabWindowManager that created its TabModelSelector")
    public void testRestoreTabFromClosedWindow_hasRemainingTabs() throws Exception {
        int windowId = 2;

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabWindowManagerSingleton.setTabWindowManagerForTesting(
                                mMockTabWindowManager));

        when(mMockNormalModel.getCount()).thenReturn(1);
        when(mMockIncognitoModel.getCount()).thenReturn(0);

        boolean success =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.restoreTabFromClosedWindow(windowId, TEST_SESSION_ID));

        Assert.assertTrue("Restoration should succeed", success);
        verify(mMockHeadlessSelector).moveTabToWindow(mMockTab, mActivity, -1);
    }

    @Test
    @MediumTest
    @RequiresRestart(
            "TabWindowManagerSingleton.setTabWindowManagerForTesting() resets the singleton to null"
                    + " on teardown, orphaning the shared ChromeTabbedActivity from the"
                    + " TabWindowManager that created its TabModelSelector")
    public void testRestoreTabFromClosedWindow_noRemainingTabs() throws Exception {
        int windowId = 2;

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabWindowManagerSingleton.setTabWindowManagerForTesting(
                                mMockTabWindowManager));

        when(mMockNormalModel.getCount()).thenReturn(0);
        when(mMockIncognitoModel.getCount()).thenReturn(0);

        boolean success =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.restoreTabFromClosedWindow(windowId, TEST_SESSION_ID));

        Assert.assertTrue("Restoration should succeed", success);
        verify(mMockHeadlessSelector).moveTabToWindow(mMockTab, mActivity, -1);
    }

    @Test
    @MediumTest
    @RequiresRestart(
            "TabWindowManagerSingleton.setTabWindowManagerForTesting() resets the singleton to null"
                    + " on teardown, orphaning the shared ChromeTabbedActivity from the"
                    + " TabWindowManager that created its TabModelSelector")
    public void testRestoreTabFromClosedWindow_moveRejected_removesObserver() {
        int windowId = 2;

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabWindowManagerSingleton.setTabWindowManagerForTesting(
                                mMockTabWindowManager));

        when(mMockHeadlessSelector.moveTabToWindow(any(), any(), anyInt())).thenReturn(false);

        boolean success =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivity.restoreTabFromClosedWindow(windowId, TEST_SESSION_ID));

        Assert.assertFalse("Restoration should fail when moveTabToWindow is rejected", success);
        ArgumentCaptor<TabObserver> observerCaptor = ArgumentCaptor.forClass(TabObserver.class);
        verify(mMockTab).addObserver(observerCaptor.capture());
        verify(mMockTab).removeObserver(observerCaptor.getValue());
    }

    @Test
    @MediumTest
    @RequiresRestart(
            "TabWindowManagerSingleton.setTabWindowManagerForTesting() resets the singleton to null"
                    + " on teardown, orphaning the shared ChromeTabbedActivity from the"
                    + " TabWindowManager that created its TabModelSelector")
    public void testRecentEntryWindowTabMenuItem_recordsReopen() {
        triggerRecentEntryWindowTabMenuItem();

        verify(mMockHeadlessSelector).moveTabToWindow(mMockTab, mActivity, -1);
        assertReopenRecorded();

        // Also verify reopen is recorded when restoration fails.
        PrefService prefs = getRegularProfilePrefs();
        ThreadUtils.runOnUiThreadBlocking(
                () -> prefs.setLong(Pref.RECENTLY_CLOSED_LAST_REOPEN_TIME_UNIX_EPOCH_MILLIS, 0L));
        Mockito.clearInvocations(mMockHeadlessSelector);
        when(mMockNormalModel.getTabById(TEST_SESSION_ID)).thenReturn(null);

        triggerRecentEntryWindowTabMenuItem();

        verify(mMockHeadlessSelector, never()).moveTabToWindow(any(), any(), anyInt());
        assertReopenRecorded();
    }

    private PrefService getRegularProfilePrefs() {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        UserPrefs.get(
                                mActivity
                                        .getTabModelSelector()
                                        .getModel(/* incognito= */ false)
                                        .getProfile()));
    }

    private void triggerRecentEntryWindowTabMenuItem() {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabWindowManagerSingleton.setTabWindowManagerForTesting(
                                mMockTabWindowManager));
        Bundle menuItemData = new Bundle();
        menuItemData.putInt(
                AppMenuPropertiesDelegateImpl.RECENT_ENTRY_SESSION_ID_BUNDLE_KEY, TEST_SESSION_ID);
        menuItemData.putInt(AppMenuPropertiesDelegateImpl.RECENT_ENTRY_INSTANCE_ID_BUNDLE_KEY, 2);

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mActivity.onMenuOrKeyboardAction(
                                R.id.recent_entry_window_tab_menu_item,
                                /* fromMenu= */ true,
                                menuItemData,
                                /* triggeringMotion= */ null));
    }

    private void assertReopenRecorded() {
        PrefService prefs = getRegularProfilePrefs();
        long lastReopenTime =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                prefs.getLong(
                                        Pref.RECENTLY_CLOSED_LAST_REOPEN_TIME_UNIX_EPOCH_MILLIS));
        Assert.assertTrue(lastReopenTime > 0);
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @EnableFeatures({ChromeFeatureList.USE_WEB_UI_NTP_ANDROID})
    public void testWebUiNtpOverrideEnabledOnStartup() {
        String ntpUrl =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ChromeSharedPreferences.getInstance()
                                    .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, true);
                            Assert.assertTrue(UrlOverrideUtils.isWebUiNtpOverrideEnabled());

                            UrlConstantResolver resolver =
                                    UrlConstantResolverFactory.getForProfile(
                                            mActivity.getCurrentTabModel().getProfile());
                            Assert.assertEquals(
                                    UrlConstantResolver.getOriginalNtpUrl(), resolver.getNtpUrl());
                            Assert.assertNotEquals(
                                    UrlConstantResolver.getOriginalNativeNtpUrl(),
                                    resolver.getNtpUrl());
                            return resolver.getNtpUrl();
                        });

        mActivityTestRule.loadUrl(ntpUrl);
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @EnableFeatures({ChromeFeatureList.BACK_GESTURE_REFLECTS_DESKTOP_BEHAVIOR})
    public void testBackGestureReflectsDesktopBehavior() {
        BackPressManager manager = mActivity.getBackPressManagerForTesting();
        Assert.assertNull(
                "MinimizeAppAndCloseTabBackPressHandler should be null on Desktop Android.",
                manager.getHandlersForTesting()[BackPressHandler.Type.MINIMIZE_APP_AND_CLOSE_TAB]);
    }

    @Test
    @MediumTest
    @EnableFeatures({ChromeFeatureList.GLIC_BACKGROUND_ACTUATION})
    public void testWarmStartRestoresActiveWindowBackgroundTabs() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        ActorForegroundServiceController mockController =
                Mockito.mock(ActorForegroundServiceController.class);
        ActorForegroundServiceController.setInstanceForTesting(mockController);

        ThreadUtils.runOnUiThreadBlocking(() -> activity.onPause());
        ThreadUtils.runOnUiThreadBlocking(() -> activity.onStop());
        ThreadUtils.runOnUiThreadBlocking(() -> activity.onWindowFocusChanged(false));

        ThreadUtils.runOnUiThreadBlocking(() -> activity.onWindowFocusChanged(true));
        ThreadUtils.runOnUiThreadBlocking(() -> activity.onStart());
        ThreadUtils.runOnUiThreadBlocking(() -> activity.onResume());

        Mockito.verify(mockController)
                .restoreActiveWindowBackgroundTabs(
                        ArgumentMatchers.eq(activity.getTabModelSelector()),
                        ArgumentMatchers.any(),
                        ArgumentMatchers.any(),
                        ArgumentMatchers.anyLong(),
                        ArgumentMatchers.eq(false));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
    public void testSplitViewVisibility_ActivityStopAndStartHidesAndShowsBothPanes()
            throws Exception {
        // Arrange: create a foreground Split View (tab0, tab1) with tab0 active.
        Tab tab0 = mPage.getTab();
        RegularNewTabPageStation page1 = mPage.openNewTabFast();
        Tab tab1 = page1.getTab();
        TabModelSelector selector = mActivity.getTabModelSelector();
        TabModel regularModel = selector.getModel(/* incognito= */ false);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                regularModel.createSplit(
                                        List.of(tab0, tab1),
                                        new SplitTabVisualData(
                                                SplitTabLayout.SIDE_BY_SIDE,
                                                /* splitRatio= */ 0.5f)));
        assertNotNull(splitTabId);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        regularModel.setIndex(
                                regularModel.indexOf(tab0), TabSelectionType.FROM_USER));
        Assert.assertFalse(ThreadUtils.runOnUiThreadBlocking(tab0::isHidden));
        Assert.assertFalse(ThreadUtils.runOnUiThreadBlocking(tab1::isHidden));
        Assert.assertEquals(
                List.of(tab0, tab1),
                ThreadUtils.runOnUiThreadBlocking(
                        () -> selector.getForegroundTabsSupplier().get()));

        // Act & Assert 1: backgrounding the Activity hides both Split View panes.
        ChromeApplicationTestUtils.fireHomeScreenIntent(
                ApplicationProvider.getApplicationContext());
        CriteriaHelper.pollUiThread(() -> tab0.isHidden() && tab1.isHidden());

        // Act & Assert 2: returning to Chrome shows both Split View panes.
        ChromeApplicationTestUtils.launchChrome(ApplicationProvider.getApplicationContext());
        CriteriaHelper.pollUiThread(() -> !tab0.isHidden() && !tab1.isHidden());
        Assert.assertEquals(
                List.of(tab0, tab1),
                ThreadUtils.runOnUiThreadBlocking(
                        () -> selector.getForegroundTabsSupplier().get()));
    }
}
