// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.os.Build.VERSION_CODES;

import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TestWatcher;
import org.junit.runner.Description;
import org.junit.runner.RunWith;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorTabModelObserver;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.embedder_support.util.UrlUtilities;

import java.util.Arrays;
import java.util.List;
import java.util.concurrent.TimeoutException;
import java.util.stream.Collectors;

/** Tests for Android NMR1 launcher shortcuts. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DoNotBatch(reason = "This class tests activity start behavior and thus cannot be batched.")
public class LauncherShortcutTest {

    /** Used for parameterized tests to toggle whether an incognito or regular tab is created. */
    public static class IncognitoParams implements ParameterProvider {
        @Override
        public Iterable<ParameterSet> getParameters() {
            return Arrays.asList(
                    new ParameterSet().value(false).name("RegularTab"),
                    new ParameterSet().value(true).name("IncognitoTab"));
        }
    }

    @Rule(order = 0)
    public ShortcutCleanupRule mShortcutCleanupRule = new ShortcutCleanupRule();

    @Rule(order = 1)
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private TabModelSelector mTabModelSelector;
    private TabModelSelectorTabModelObserver mTabModelObserver;
    private final CallbackHelper mTabAddedCallback = new CallbackHelper();

    @Before
    public void setUp() {
        mActivityTestRule.startOnBlankPage();
        mTabModelSelector = mActivityTestRule.getActivity().getTabModelSelector();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModelObserver =
                            new TabModelSelectorTabModelObserver(mTabModelSelector) {
                                @Override
                                public void didAddTab(
                                        Tab tab,
                                        @TabLaunchType int type,
                                        @TabCreationState int creationState,
                                        boolean markedForSelection) {
                                    mTabAddedCallback.notifyCalled();
                                }
                            };
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mTabModelObserver != null) {
                        mTabModelObserver.destroy();
                    }
                });
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testLauncherShortcut_OpenIncognitoWhenOnlyIncognitoInstancesExist()
            throws Exception {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);

        ChromeTabbedActivity incognitoActivity =
                mActivityTestRule.getActivityTestRule().newIncognitoWindowFromMenu();

        ChromeTabbedActivity regularActivity = mActivityTestRule.getActivity();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    regularActivity.finishAndRemoveTask();
                });

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            MultiWindowUtils.getInstanceCount(
                                    PersistedInstanceType.ACTIVE | PersistedInstanceType.REGULAR),
                            Matchers.is(0));
                });

        TabModelSelector incognitoSelector = incognitoActivity.getTabModelSelector();
        int initialTabCount =
                ThreadUtils.runOnUiThreadBlocking(() -> incognitoSelector.getTotalTabCount());

        Intent intent = new Intent(LauncherShortcutActivity.ACTION_OPEN_NEW_TAB);
        intent.setClass(incognitoActivity, LauncherShortcutActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        ContextUtils.getApplicationContext().startActivity(intent);

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            incognitoSelector.getTotalTabCount(), Matchers.is(initialTabCount + 1));
                });
    }

    @Test
    @MediumTest
    @ParameterAnnotations.UseMethodParameter(IncognitoParams.class)
    public void testLauncherShortcut(boolean incognito) throws Exception {
        int initialTabCount =
                ThreadUtils.runOnUiThreadBlocking(() -> mTabModelSelector.getTotalTabCount());

        Intent intent =
                new Intent(
                        incognito
                                ? (IncognitoUtils.shouldOpenIncognitoAsWindow()
                                        ? LauncherShortcutActivity.ACTION_OPEN_NEW_INCOGNITO_WINDOW
                                        : LauncherShortcutActivity.ACTION_OPEN_NEW_INCOGNITO_TAB)
                                : LauncherShortcutActivity.ACTION_OPEN_NEW_TAB);
        intent.setClass(mActivityTestRule.getActivity(), LauncherShortcutActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        InstrumentationRegistry.getInstrumentation().startActivitySync(intent);
        if (incognito && IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            CriteriaHelper.pollUiThread(
                    () -> {
                        List<Activity> runningActivities = ApplicationStatus.getRunningActivities();
                        Criteria.checkThat(
                                "Incorrect number of running activities.",
                                runningActivities.size(),
                                Matchers.is(2));
                        Criteria.checkThat(
                                "Running activities should contain a regular"
                                        + " ChromeTabbedActivity.",
                                runningActivities.stream()
                                        .anyMatch(
                                                activity ->
                                                        activity instanceof ChromeTabbedActivity cta
                                                                && !cta.isIncognitoWindow()),
                                Matchers.is(true));
                        Criteria.checkThat(
                                "Running activities should contain an incognito"
                                        + " ChromeTabbedActivity.",
                                runningActivities.stream()
                                        .anyMatch(
                                                activity ->
                                                        activity instanceof ChromeTabbedActivity cta
                                                                && cta.isIncognitoWindow()),
                                Matchers.is(true));
                    });
        } else {
            mTabAddedCallback.waitForCallback(0);
            // Verify NTP was created.
            Tab activityTab = mActivityTestRule.getActivityTab();
            Assert.assertEquals(
                    "Incorrect tab launch type.",
                    TabLaunchType.FROM_LAUNCHER_SHORTCUT,
                    activityTab.getLaunchType());

            Assert.assertTrue(
                    "Tab should be an NTP. Tab url: "
                            + ChromeTabUtils.getUrlOnUiThread(activityTab),
                    UrlUtilities.isNtpUrl(ChromeTabUtils.getUrlOnUiThread(activityTab)));

            // Verify tab model.
            Assert.assertEquals(
                    "Incorrect tab model selected.",
                    incognito,
                    mTabModelSelector.isIncognitoSelected());
            int tabCount =
                    ThreadUtils.runOnUiThreadBlocking(() -> mTabModelSelector.getTotalTabCount());
            Assert.assertEquals("Incorrect total tab count.", initialTabCount + 1, tabCount);
            Assert.assertEquals(
                    "Incorrect normal tab count.",
                    incognito ? initialTabCount : initialTabCount + 1,
                    mActivityTestRule.tabsCount(false));
            Assert.assertEquals(
                    "Incorrect incognito tab count.",
                    incognito ? 1 : 0,
                    mActivityTestRule.tabsCount(true));
        }
    }

    @Test
    @MediumTest
    @ParameterAnnotations.UseMethodParameter(IncognitoParams.class)
    @MinAndroidSdkLevel(VERSION_CODES.S)
    public void testLauncherShortcut_SplitScreenLaunch(boolean incognito) throws Exception {
        Intent intent =
                new Intent(
                        incognito
                                ? LauncherShortcutActivity.ACTION_OPEN_NEW_INCOGNITO_TAB
                                : LauncherShortcutActivity.ACTION_OPEN_NEW_TAB);
        intent.setClass(mActivityTestRule.getActivity(), LauncherShortcutActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        // The intent originating from the task bar shortcut drag to split screen is expected to
        // contain FLAG_ACTIVITY_MULTIPLE_TASK.
        intent.addFlags(Intent.FLAG_ACTIVITY_MULTIPLE_TASK);

        CtaPageStation newWindowPage =
                Triggers.startActivityTo(intent)
                        .reach(
                                CtaPageStation.newGenericBuilder()
                                        .withIncognito(incognito)
                                        .inNewWindow());
        ChromeTabbedActivity newWindowActivity = newWindowPage.getActivity();

        // Verify that a new Chrome instance was created.
        Assert.assertEquals(
                "Number of Chrome instances should be correct.",
                2,
                MultiWindowUtils.getInstanceCount(PersistedInstanceType.ANY));

        // Verify NTP was created in the new activity.
        Tab activityTab = newWindowPage.getTab();
        Assert.assertEquals(
                "Incorrect tab launch type.",
                TabLaunchType.FROM_LAUNCHER_SHORTCUT,
                activityTab.getLaunchType());

        Assert.assertTrue(
                "Tab should have the NTP tab url: " + ChromeTabUtils.getUrlOnUiThread(activityTab),
                UrlUtilities.isNtpUrl(ChromeTabUtils.getUrlOnUiThread(activityTab)));

        // Verify the tab model.
        Assert.assertEquals(
                "Incorrect tab model selected.",
                incognito,
                newWindowActivity.getTabModelSelector().isIncognitoSelected());
    }

    @Test(expected = TimeoutException.class)
    @MediumTest
    public void testInvalidIntent() throws TimeoutException {
        Intent intent = new Intent("fooAction");
        intent.setClass(mActivityTestRule.getActivity(), LauncherShortcutActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        InstrumentationRegistry.getInstrumentation().startActivitySync(intent);

        mTabAddedCallback.waitForCallback(0);
    }

    @Test
    @MediumTest
    public void testManifestShortcuts() {
        ShortcutManager shortcutManager =
                mActivityTestRule.getActivity().getSystemService(ShortcutManager.class);
        List<ShortcutInfo> shortcuts = shortcutManager.getManifestShortcuts();
        Assert.assertEquals("Incorrect number of manifest shortcuts.", 1, shortcuts.size());
        Assert.assertEquals(
                "Incorrect manifest shortcut id.", "new-tab-shortcut", shortcuts.get(0).getId());
    }

    private void testDynamicShortcutsInternal() {
        List<String> expectedLabelsWhenIncognitoEnabled;
        List<String> expectedLabelsWhenIncognitoDisabled;
        int expectedSizeWhenIncognitoEnabled;
        int expectedSizeWhenIncognitoDisabled;
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            if (DeviceInfo.isDesktop()) {
                expectedLabelsWhenIncognitoEnabled = Arrays.asList("New Incognito window");
                expectedLabelsWhenIncognitoDisabled = Arrays.asList();
                expectedSizeWhenIncognitoEnabled = 1;
                expectedSizeWhenIncognitoDisabled = 0;
            } else {
                expectedLabelsWhenIncognitoEnabled =
                        Arrays.asList("New window", "New Incognito window");
                expectedLabelsWhenIncognitoDisabled = Arrays.asList("New window");
                expectedSizeWhenIncognitoEnabled = 2;
                expectedSizeWhenIncognitoDisabled = 1;
            }
        } else {
            expectedLabelsWhenIncognitoEnabled = Arrays.asList("New Incognito tab");
            expectedLabelsWhenIncognitoDisabled = Arrays.asList();
            expectedSizeWhenIncognitoEnabled = 1;
            expectedSizeWhenIncognitoDisabled = 0;
        }

        IncognitoUtils.setEnabledForTesting(true);
        LauncherShortcutActivity.updateDynamicLauncherShortcuts(
                mActivityTestRule.getProfile(false));
        ShortcutManager shortcutManager =
                mActivityTestRule.getActivity().getSystemService(ShortcutManager.class);

        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    List<ShortcutInfo> shortcuts = shortcutManager.getDynamicShortcuts();
                    List<String> actualLabels =
                            shortcuts.stream()
                                    .map(shortcut -> shortcut.getLongLabel().toString())
                                    .collect(Collectors.toList());
                    Criteria.checkThat(
                            "The number of shortcuts was incorrect.",
                            actualLabels.size(),
                            Matchers.is(expectedSizeWhenIncognitoEnabled));
                    Criteria.checkThat(
                            "The list did not contain all expected labels.",
                            actualLabels.containsAll(expectedLabelsWhenIncognitoEnabled),
                            Matchers.is(true));
                });

        IncognitoUtils.setEnabledForTesting(false);
        LauncherShortcutActivity.updateDynamicLauncherShortcuts(
                mActivityTestRule.getProfile(false));
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    List<ShortcutInfo> shortcuts = shortcutManager.getDynamicShortcuts();
                    List<String> actualLabels =
                            shortcuts.stream()
                                    .map(shortcut -> shortcut.getLongLabel().toString())
                                    .collect(Collectors.toList());
                    Criteria.checkThat(
                            "Incorrect number of dynamic shortcuts.",
                            actualLabels.size(),
                            Matchers.is(expectedSizeWhenIncognitoDisabled));
                    Criteria.checkThat(
                            "The list did not contain all expected labels.",
                            actualLabels.containsAll(expectedLabelsWhenIncognitoDisabled),
                            Matchers.is(true));
                });

        IncognitoUtils.setEnabledForTesting(true);
        LauncherShortcutActivity.updateDynamicLauncherShortcuts(
                mActivityTestRule.getProfile(false));
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    List<ShortcutInfo> shortcuts = shortcutManager.getDynamicShortcuts();
                    List<String> actualLabels =
                            shortcuts.stream()
                                    .map(shortcut -> shortcut.getLongLabel().toString())
                                    .collect(Collectors.toList());
                    Criteria.checkThat(
                            "Incorrect number of dynamic shortcuts after re-enabling incognito.",
                            actualLabels.size(),
                            Matchers.is(expectedSizeWhenIncognitoEnabled));
                    Criteria.checkThat(
                            "The list did not contain all expected labels.",
                            actualLabels.containsAll(expectedLabelsWhenIncognitoEnabled),
                            Matchers.is(true));
                });
    }

    @Test
    @SmallTest
    public void testDynamicShortcuts() {
        testDynamicShortcutsInternal();
    }

    private void testDynamicShortcuts_LanguageChangeInternal() {
        IncognitoUtils.setEnabledForTesting(true);
        LauncherShortcutActivity.updateDynamicLauncherShortcuts(
                mActivityTestRule.getProfile(false));

        List<String> expectedLabels;
        int expectedSize;
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            if (DeviceInfo.isDesktop()) {
                expectedLabels = Arrays.asList("New Incognito window");
                expectedSize = 1;
            } else {
                expectedLabels = Arrays.asList("New window", "New Incognito window");
                expectedSize = 2;
            }
        } else {
            expectedLabels = Arrays.asList("New Incognito tab");
            expectedSize = 1;
        }

        ShortcutManager shortcutManager =
                mActivityTestRule.getActivity().getSystemService(ShortcutManager.class);

        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    List<ShortcutInfo> shortcuts = shortcutManager.getDynamicShortcuts();
                    List<String> actualLabels =
                            shortcuts.stream()
                                    .map(shortcut -> shortcut.getLongLabel().toString())
                                    .collect(Collectors.toList());
                    Criteria.checkThat(
                            "The number of shortcuts was incorrect.",
                            actualLabels.size(),
                            Matchers.is(expectedSize));
                    Criteria.checkThat(
                            "The list did not contain all expected labels.",
                            actualLabels.containsAll(expectedLabels),
                            Matchers.is(true));
                });

        LauncherShortcutActivity.setDynamicShortcutStringForTesting("Foo");
        LauncherShortcutActivity.updateDynamicLauncherShortcuts(
                mActivityTestRule.getProfile(false));

        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    List<ShortcutInfo> shortcuts = shortcutManager.getDynamicShortcuts();
                    Criteria.checkThat(
                            "Incorrect number of dynamic shortcuts after updating.",
                            shortcuts.size(),
                            Matchers.is(expectedSize));
                    Criteria.checkThat(
                            "Incorrect label after updating.",
                            shortcuts.get(0).getLongLabel().toString(),
                            Matchers.is("Foo"));
                });
    }

    @Test
    @SmallTest
    public void testDynamicShortcuts_LanguageChange() {
        testDynamicShortcuts_LanguageChangeInternal();
    }

    @Test
    @MediumTest
    public void testLauncherShortcut_DuplicateIntentsDeduplicated() throws Exception {
        int initialTabCount =
                ThreadUtils.runOnUiThreadBlocking(() -> mTabModelSelector.getTotalTabCount());

        android.content.Context context = ContextUtils.getApplicationContext();
        Intent intent1 = new Intent(LauncherShortcutActivity.ACTION_OPEN_NEW_TAB);
        intent1.setClass(context, LauncherShortcutActivity.class);
        intent1.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        Intent intent2 = new Intent(LauncherShortcutActivity.ACTION_OPEN_NEW_TAB);
        intent2.setClass(context, LauncherShortcutActivity.class);
        intent2.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    context.startActivity(intent1);
                    context.startActivity(intent2);
                });

        mTabAddedCallback.waitForCallback(0);

        // Wait a little bit to make sure no extra tab is added by the duplicate intent.
        try {
            mTabAddedCallback.waitForCallback(1, 1, 2, java.util.concurrent.TimeUnit.SECONDS);
            Assert.fail("A second tab was added when duplicate intents were sent back-to-back!");
        } catch (TimeoutException e) {
            // Expected: no second tab added.
        }

        int tabCount =
                ThreadUtils.runOnUiThreadBlocking(() -> mTabModelSelector.getTotalTabCount());
        Assert.assertEquals(
                "Incorrect total tab count. Duplicate intent was not deduplicated.",
                initialTabCount + 1,
                tabCount);
    }

    private static class ShortcutCleanupRule extends TestWatcher {
        @Override
        protected void finished(Description description) {
            // Drain pending shortcut updates on sTaskRunner after mActivityTestRule closes all
            // activities so no new deferred startup updates can be enqueued, then clear dynamic
            // shortcuts.
            CallbackHelper taskRunnerFlushed = new CallbackHelper();
            LauncherShortcutActivity.clearDynamicShortcutsForTesting(
                    taskRunnerFlushed::notifyCalled);
            try {
                taskRunnerFlushed.waitForOnly();
            } catch (TimeoutException e) {
                throw new AssertionError("Timed out clearing dynamic shortcuts", e);
            }

            ShortcutManager shortcutManager =
                    ContextUtils.getApplicationContext().getSystemService(ShortcutManager.class);
            List<ShortcutInfo> remainingShortcuts = shortcutManager.getDynamicShortcuts();
            Assert.assertEquals(
                    "Dynamic shortcuts should be cleared", 0, remainingShortcuts.size());
        }
    }
}
