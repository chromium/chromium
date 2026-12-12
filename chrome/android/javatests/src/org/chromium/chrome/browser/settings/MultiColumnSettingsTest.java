// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.annotation.Nullable;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import androidx.fragment.app.FragmentManager;
import androidx.preference.Preference;
import androidx.preference.PreferenceFragmentCompat;
import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.UsedByReflection;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.browser_ui.settings.EmbeddableSettingsPage;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.site_settings.SingleWebsiteSettings;
import org.chromium.components.browser_ui.site_settings.WebsiteAddress;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.BlankUiTestActivity;

import java.util.HashMap;
import java.util.Map;

/** Tests for {@link MultiColumnSettings}. */
@Batch(Batch.PER_CLASS)
@RunWith(ChromeJUnit4ClassRunner.class)
public class MultiColumnSettingsTest {

    @Rule
    public SettingsTestRule<MainSettings> mSettingsTestRule =
            new SettingsTestRule<>(MainSettings.class);

    @Rule
    public BaseActivityTestRule<BlankUiTestActivity> mBlankUiActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @After
    public void tearDown() {
        if (mSettingsTestRule.getActivity() != null) {
            mSettingsTestRule.finishActivity();
        }
        if (mBlankUiActivityTestRule.getActivity() != null) {
            mBlankUiActivityTestRule.finishActivity();
        }
    }

    // Hack to trick the test target about back stack entries.
    // In this test, count is enough.
    private static class TestFragmentManager extends FragmentManager {
        private int mBackStackCount;

        void addBackStack() {
            ++mBackStackCount;
        }

        void removeBackStack() {
            ++mBackStackCount;
        }

        void clearBackStack() {
            mBackStackCount = 0;
        }

        @Override
        public int getBackStackEntryCount() {
            return mBackStackCount;
        }
    }

    // Stub fragment instance of EmbeddableSettingsPage providing a fake page title instance.
    @UsedByReflection("MultiColumnSettingsTest.java")
    public static class TestFragment extends Fragment implements EmbeddableSettingsPage {
        // Tests use reference equality to test for different fragments, so cannot use
        // ObservableSuppliers.alwaysNull().
        private final MonotonicObservableSupplier<String> mTitleSupplier =
                ObservableSuppliers.createMonotonic();

        @UsedByReflection("MultiColumnSettingsTest.java")
        public TestFragment() {}

        @Override
        public MonotonicObservableSupplier<String> getPageTitle() {
            return mTitleSupplier;
        }

        @Override
        public @AnimationType int getAnimationType() {
            return AnimationType.PROPERTY;
        }
    }

    // Stub page that no main menu row opens, like a page that is reached from another page.
    public static class TestSubPageFragment extends TestFragment {}

    // Fragment that is not an EmbeddableSettingsPage, so an intent must not put it in the detail
    // pane.
    @UsedByReflection("MultiColumnSettingsTest.java")
    public static class NonEmbeddableTestFragment extends Fragment {
        @UsedByReflection("MultiColumnSettingsTest.java")
        public NonEmbeddableTestFragment() {}
    }

    @Before
    public void setUp() {
        MainSettings.setSkipPreferencesForTesting(true);
    }

    // Creation of fragments (specifically, ObservableSupplierImpl) requires
    // to run on non instrumentation thread.
    @Test
    @SmallTest
    @UiThreadTest
    public void testFragmentTracker() {
        ObserverList<MultiColumnSettings.Observer> observers = new ObserverList<>();
        var fragmentManager = new TestFragmentManager();

        var fragmentTracker = new MultiColumnSettings.FragmentTracker(observers);
        assertEquals(0, fragmentTracker.mTitles.size());

        // Simulate loading the main page at the left pane.
        var mainFragment = new MainSettings();
        fragmentTracker.onFragmentResumed(fragmentManager, mainFragment);
        // Detailed paget title should be not affected.
        assertEquals(0, fragmentTracker.mTitles.size());

        // Load a detailed page.
        var fragment1 = new TestFragment();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment1);

        assertEquals(1, fragmentTracker.mTitles.size());
        {
            var title1 = fragmentTracker.mTitles.get(0);
            assertSame(fragment1.getPageTitle(), title1.titleSupplier);
            assertEquals(0, title1.backStackCount);
        }

        // Load another detailed page.
        var fragment2 = new TestFragment();
        fragmentManager.addBackStack();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment2);

        assertEquals(2, fragmentTracker.mTitles.size());
        {
            var title1 = fragmentTracker.mTitles.get(0);
            assertSame(fragment1.getPageTitle(), title1.titleSupplier);
            assertEquals(0, title1.backStackCount);

            var title2 = fragmentTracker.mTitles.get(1);
            assertSame(fragment2.getPageTitle(), title2.titleSupplier);
            assertEquals(1, title2.backStackCount);
        }

        // Load yet another detailed page.
        var fragment3 = new TestFragment();
        fragmentManager.addBackStack();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment3);

        assertEquals(3, fragmentTracker.mTitles.size());
        {
            var title1 = fragmentTracker.mTitles.get(0);
            assertSame(fragment1.getPageTitle(), title1.titleSupplier);
            assertEquals(0, title1.backStackCount);

            var title2 = fragmentTracker.mTitles.get(1);
            assertSame(fragment2.getPageTitle(), title2.titleSupplier);
            assertEquals(1, title2.backStackCount);

            var title3 = fragmentTracker.mTitles.get(2);
            assertSame(fragment3.getPageTitle(), title3.titleSupplier);
            assertEquals(2, title3.backStackCount);
        }

        // Restart the second fragment. The stack should be shrunk.
        fragmentManager.removeBackStack();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment2);

        assertEquals(2, fragmentTracker.mTitles.size());
        {
            var title1 = fragmentTracker.mTitles.get(0);
            assertSame(fragment1.getPageTitle(), title1.titleSupplier);
            assertEquals(0, title1.backStackCount);

            var title2 = fragmentTracker.mTitles.get(1);
            assertSame(fragment2.getPageTitle(), title2.titleSupplier);
            assertEquals(1, title2.backStackCount);
        }

        // Emulation of the tap on a menu item in the main menu.
        var fragment4 = new TestFragment();
        fragmentManager.clearBackStack();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment4);

        assertEquals(1, fragmentTracker.mTitles.size());
        {
            var title1 = fragmentTracker.mTitles.get(0);
            assertSame(fragment4.getPageTitle(), title1.titleSupplier);
            assertEquals(0, title1.backStackCount);
        }
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testFragmentTracker_RestoreTitles_WithUnmatchedUuid() {
        ObserverList<MultiColumnSettings.Observer> observers = new ObserverList<>();
        var fragmentManager = new TestFragmentManager();

        var fragmentTracker = new MultiColumnSettings.FragmentTracker(observers);

        var fragment1 = new TestFragment();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment1);

        var fragment2 = new TestFragment();
        fragmentManager.addBackStack();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment2);

        var fragment3 = new TestFragment();
        fragmentManager.addBackStack();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment3);

        assertEquals(3, fragmentTracker.mTitles.size());

        Bundle bundle = new Bundle();
        fragmentTracker.saveTitles(bundle);

        // Simulate activity recreation where fragment2 was an intermediate fragment replaced
        // in-place without backstack, and fragment2Replacement (like EmptyFragment) was restored
        // from backstack instead.
        var fragment2Replacement = new TestFragment();
        Map<String, EmbeddableSettingsPage> uuidMap = new HashMap<>();
        uuidMap.put(MultiColumnSettings.getUUID(fragment1), fragment1);
        uuidMap.put(MultiColumnSettings.getUUID(fragment2Replacement), fragment2Replacement);
        uuidMap.put(MultiColumnSettings.getUUID(fragment3), fragment3);

        var newFragmentTracker = new MultiColumnSettings.FragmentTracker(observers);
        newFragmentTracker.restoreTitles(bundle, uuidMap);

        assertEquals(3, newFragmentTracker.mTitles.size());
        assertSame(fragment1.getPageTitle(), newFragmentTracker.mTitles.get(0).titleSupplier);
        assertEquals(0, newFragmentTracker.mTitles.get(0).backStackCount);

        assertSame(
                fragment2Replacement.getPageTitle(),
                newFragmentTracker.mTitles.get(1).titleSupplier);
        assertEquals(1, newFragmentTracker.mTitles.get(1).backStackCount);

        assertSame(fragment3.getPageTitle(), newFragmentTracker.mTitles.get(2).titleSupplier);
        assertEquals(2, newFragmentTracker.mTitles.get(2).backStackCount);
    }

    @Test
    @SmallTest
    @UiThreadTest
    public void testFragmentTracker_RestoreTitles_WithMissingUuidAndNoReplacement() {
        ObserverList<MultiColumnSettings.Observer> observers = new ObserverList<>();
        var fragmentManager = new TestFragmentManager();

        var fragmentTracker = new MultiColumnSettings.FragmentTracker(observers);

        var fragment1 = new TestFragment();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment1);

        var fragment2 = new TestFragment();
        fragmentManager.addBackStack();
        fragmentTracker.onFragmentResumed(fragmentManager, fragment2);

        Bundle bundle = new Bundle();
        fragmentTracker.saveTitles(bundle);

        // Only fragment1 is present in uuidMap, fragment2 is completely missing with no
        // replacement.
        Map<String, EmbeddableSettingsPage> uuidMap = new HashMap<>();
        uuidMap.put(MultiColumnSettings.getUUID(fragment1), fragment1);

        var newFragmentTracker = new MultiColumnSettings.FragmentTracker(observers);
        // Must not crash with NullPointerException. See https://crbug.com/542323396
        newFragmentTracker.restoreTitles(bundle, uuidMap);

        assertEquals(1, newFragmentTracker.mTitles.size());
        assertSame(fragment1.getPageTitle(), newFragmentTracker.mTitles.get(0).titleSupplier);
        assertEquals(0, newFragmentTracker.mTitles.get(0).backStackCount);
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testSinglePane() {
        SettingsActivityInterface activity = startSettings();
        MultiColumnSettings settings = (MultiColumnSettings) activity.getMultiColumnSettings();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            "Layout should be slideable (panes stacked) on phones",
                            settings.getSlidingPaneLayout().isSlideable());
                });
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.ONLY_TABLET)
    public void testTwoPane() {
        SettingsActivityInterface activity = startSettings();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    activity.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
                });

        InstrumentationRegistry.getInstrumentation().waitForIdleSync();

        MultiColumnSettings settings = (MultiColumnSettings) activity.getMultiColumnSettings();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(
                            "Layout should NOT be slideable (panes side-by-side) on tablets",
                            settings.getSlidingPaneLayout().isSlideable());
                });
    }

    public static class TestMainSettings extends MainSettings {
        private final Profile mMockProfile = Mockito.mock(Profile.class);

        public TestMainSettings() {
            setProfile(mMockProfile);
            setSkipUpdatePreferencesForTesting(true);
        }

        @Override
        public Profile getProfile() {
            return mMockProfile;
        }

        @Override
        public void onCreatePreferences(
                @Nullable Bundle savedInstanceState, @Nullable String rootKey) {
            // Populate screen with a placeholder preference header targeting TestFragment.
            // PreferenceHeaderFragmentCompat.onCreateInitialDetailFragment() inspects category 0
            // in this screen to determine and instantiate the default detail pane fragment.
            var screen = getPreferenceManager().createPreferenceScreen(requireContext());
            var pref = new Preference(requireContext());
            pref.setFragment(TestFragment.class.getName());
            screen.addPreference(pref);
            setPreferenceScreen(screen);
        }
    }

    public static class TestMultiColumnSettings extends MultiColumnSettings {
        private final MainSettings mMainSettings = new TestMainSettings();
        private Fragment mInitialDetailFragment;
        private boolean mInitialDetailFragmentCreated;
        private @TriState int mIsTwoColumnForTesting = TriState.NOT_SET;

        void setIsTwoColumnForTesting(@TriState int isTwoColumn) {
            mIsTwoColumnForTesting = isTwoColumn;
        }

        @Override
        boolean isTwoColumn() {
            if (mIsTwoColumnForTesting != TriState.NOT_SET) {
                return mIsTwoColumnForTesting == TriState.TRUE;
            }
            return super.isTwoColumn();
        }

        @Override
        public PreferenceFragmentCompat onCreatePreferenceHeader() {
            return mMainSettings;
        }

        @Override
        public Fragment onCreateInitialDetailFragment() {
            if (!mInitialDetailFragmentCreated) {
                // Note that this may legitimately return null.
                mInitialDetailFragment = super.onCreateInitialDetailFragment();
                mInitialDetailFragmentCreated = true;
            }
            return mInitialDetailFragment;
        }
    }

    /**
     * Fragment that hosts settings in a browser tab, like {@code SettingsHostFragment} does in
     * production. {@link MultiColumnSettings} is created by the framework, so it resolves whether
     * it is shown in a tab from its host in {@code onAttach()}.
     */
    public static class TestSettingsHostFragment extends Fragment implements SettingsHost {
        /** Container that holds the hosted settings fragment. */
        private final int mContentId = View.generateViewId();

        @Override
        public View onCreateView(
                LayoutInflater inflater,
                @Nullable ViewGroup container,
                @Nullable Bundle savedInstanceState) {
            FrameLayout content = new FrameLayout(requireContext());
            content.setId(mContentId);
            return content;
        }

        @Override
        public boolean isShownInTab() {
            return true;
        }

        void addSettingsFragment(Fragment settings) {
            getChildFragmentManager().beginTransaction().add(mContentId, settings).commitNow();
        }
    }

    /**
     * Adds {@code settings} to {@code activity} below a host fragment that reports settings as
     * shown in a tab, mirroring production where {@code SettingsHostFragment} hosts {@link
     * MultiColumnSettings} in a tab.
     */
    private static void addSettingsInTab(
            FragmentActivity activity, int containerId, Fragment settings) {
        TestSettingsHostFragment host = new TestSettingsHostFragment();
        activity.getSupportFragmentManager().beginTransaction().add(containerId, host).commitNow();
        host.addSettingsFragment(settings);
    }

    @Test
    @SmallTest
    public void testProcessPendingFragmentIntent_ConsumesAndRemovesIntentExtras() {
        Intent intent = new Intent();
        intent.putExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, TestFragment.class.getName());
        intent.putExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT_ARGUMENTS, new Bundle());
        intent.putExtra(SettingsIntentUtil.EXTRA_ADD_TO_BACK_STACK, true);
        intent.putExtra(SettingsIntentUtil.EXTRA_FRAGMENT_TAG, "test_tag");

        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setPendingFragmentIntent(intent);

                    activity.getSupportFragmentManager()
                            .beginTransaction()
                            .add(android.R.id.content, settings)
                            .commitNow();

                    settings.onCreateInitialDetailFragment();

                    assertFalse(
                            "EXTRA_SHOW_FRAGMENT should be consumed and removed from intent",
                            intent.hasExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT));
                    assertFalse(
                            "EXTRA_SHOW_FRAGMENT_ARGUMENTS should be consumed and removed from"
                                    + " intent",
                            intent.hasExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT_ARGUMENTS));
                    assertFalse(
                            "EXTRA_ADD_TO_BACK_STACK should be consumed and removed from intent",
                            intent.hasExtra(SettingsIntentUtil.EXTRA_ADD_TO_BACK_STACK));
                    assertFalse(
                            "EXTRA_FRAGMENT_TAG should be consumed and removed from intent",
                            intent.hasExtra(SettingsIntentUtil.EXTRA_FRAGMENT_TAG));
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testProcessPendingFragmentIntent_MainSettings_ReturnsNull() {
        FeatureOverrides.enable(ChromeFeatureList.SETTINGS_IN_TAB);
        Intent intent = new Intent();
        intent.putExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, MainSettings.class.getName());

        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setPendingFragmentIntent(intent);

                    addSettingsInTab(activity, android.R.id.content, settings);

                    // Ensure we don't instantiate a second instance of MainSettings as a detail
                    // fragment.
                    assertNull(
                            "MainSettings intent should not instantiate a detail fragment",
                            settings.onCreateInitialDetailFragment());

                    // Verify that MainSettings is created as the header fragment.
                    var header = settings.onCreatePreferenceHeader();
                    assertNotNull("MainSettings header fragment should be created", header);
                    assertTrue(
                            "Header fragment should be instance of MainSettings",
                            header instanceof TestMainSettings);
                });
    }

    /**
     * Regression test for https://crbug.com/563146381. When settings is hosted in an activity
     * rather than a tab, an intent naming MainSettings must not instantiate a second MainSettings
     * for the detail pane, because the header pane already has one.
     */
    @Test
    @SmallTest
    public void testProcessPendingFragmentIntent_MainSettings_NotShownInTab() {
        Intent intent = new Intent();
        intent.putExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, MainSettings.class.getName());

        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setPendingFragmentIntent(intent);

                    // BlankUiTestActivity is not a SettingsHost, so settings is not shown in a
                    // tab, which is how SettingsActivity hosts MultiColumnSettings.
                    activity.getSupportFragmentManager()
                            .beginTransaction()
                            .add(android.R.id.content, settings)
                            .commitNow();

                    // PreferenceHeaderFragmentCompat already called this during onViewCreated().
                    // TestMultiColumnSettings caches that result.
                    Fragment detailFragment = settings.onCreateInitialDetailFragment();
                    assertFalse(
                            "MainSettings intent must not create a second MainSettings in the"
                                    + " detail pane",
                            detailFragment instanceof MainSettings);
                    // The intent is handled as if it named no fragment at all, so the detail pane
                    // falls back to the fragment of the first preference header.
                    assertTrue(
                            "Detail pane should fall back to the default detail fragment",
                            detailFragment instanceof TestFragment);

                    // Verify that MainSettings is still created as the header fragment.
                    assertTrue(
                            "Header fragment should be an instance of MainSettings",
                            settings.onCreatePreferenceHeader() instanceof TestMainSettings);
                });
    }

    /**
     * An intent must not be able to put a fragment that is not an {@link EmbeddableSettingsPage} in
     * the detail pane. https://crbug.com/592298349
     */
    @Test
    @SmallTest
    public void testProcessPendingFragmentIntent_NonEmbeddableFragment_NotInstantiated() {
        Intent intent = new Intent();
        intent.putExtra(
                SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, NonEmbeddableTestFragment.class.getName());
        intent.putExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT_ARGUMENTS, new Bundle());

        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setPendingFragmentIntent(intent);

                    activity.getSupportFragmentManager()
                            .beginTransaction()
                            .add(android.R.id.content, settings)
                            .commitNow();

                    // PreferenceHeaderFragmentCompat already called this during onViewCreated().
                    // TestMultiColumnSettings caches that result.
                    Fragment detailFragment = settings.onCreateInitialDetailFragment();
                    assertFalse(
                            "A fragment that is not embeddable must not be instantiated",
                            detailFragment instanceof NonEmbeddableTestFragment);
                    // The intent is handled as if it named no fragment at all, so the detail pane
                    // falls back to the fragment of the first preference header.
                    assertTrue(
                            "Detail pane should fall back to the default detail fragment",
                            detailFragment instanceof TestFragment);

                    // The extras are consumed even though they were rejected.
                    assertFalse(intent.hasExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT));
                    assertFalse(intent.hasExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT_ARGUMENTS));
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testProcessPendingFragmentIntent_SubpageFragment_InstantiatesWithThemedContext() {
        FeatureOverrides.enable(ChromeFeatureList.SETTINGS_IN_TAB);
        Intent intent = new Intent();
        intent.putExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, TestFragment.class.getName());

        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setPendingFragmentIntent(intent);

                    addSettingsInTab(activity, android.R.id.content, settings);

                    Fragment detailFragment = settings.onCreateInitialDetailFragment();
                    assertNotNull("Detail fragment should be instantiated", detailFragment);
                    assertTrue(
                            "Detail fragment should be TestFragment instance",
                            detailFragment instanceof TestFragment);

                    // Verify that settings.requireContext() (which was passed to
                    // Fragment.instantiate) carries R.style.ThemeOverlay_Chromium_Settings by
                    // checking that preferenceTheme resolves.
                    Context context = settings.requireContext();
                    TypedValue tv = new TypedValue();
                    assertTrue(
                            "Theme should resolve preferenceTheme attribute from"
                                    + " ThemeOverlay_Chromium_Settings",
                            context.getTheme().resolveAttribute(R.attr.preferenceTheme, tv, true));
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testOnCreateInitialDetailFragment_SettingsInTab_TwoColumnMode() {
        FeatureOverrides.enable(ChromeFeatureList.SETTINGS_IN_TAB);
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setIsTwoColumnForTesting(TriState.TRUE);

                    addSettingsInTab(activity, android.R.id.content, settings);

                    assertNotNull(
                            "In two-column mode, onCreateInitialDetailFragment should return"
                                    + " default detail fragment",
                            settings.onCreateInitialDetailFragment());
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testOnCreateInitialDetailFragment_SettingsInTab_SingleColumnMode() {
        FeatureOverrides.enable(ChromeFeatureList.SETTINGS_IN_TAB);
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setIsTwoColumnForTesting(TriState.FALSE);

                    addSettingsInTab(activity, android.R.id.content, settings);

                    assertNull(
                            "In single-column mode, onCreateInitialDetailFragment should return"
                                    + " null",
                            settings.onCreateInitialDetailFragment());
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testUpdateHeaderPaneFocusability() {
        FeatureOverrides.enable(ChromeFeatureList.SETTINGS_IN_TAB);
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setIsTwoColumnForTesting(TriState.FALSE);

                    addSettingsInTab(activity, android.R.id.content, settings);

                    ViewGroup headerGroup =
                            settings.requireView().findViewById(R.id.preferences_header);
                    assertNotNull(headerGroup);

                    // In single-column mode with detail pane open, header is hidden and its
                    // descendants are blocked.
                    settings.showDetailFragment(new TestFragment(), false, null);
                    assertEquals(View.INVISIBLE, headerGroup.getVisibility());
                    assertEquals(
                            ViewGroup.FOCUS_BLOCK_DESCENDANTS,
                            headerGroup.getDescendantFocusability());
                    assertEquals(
                            View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS,
                            headerGroup.getImportantForAccessibility());

                    // In two-column mode, header is visible and its descendants are allowed.
                    settings.setIsTwoColumnForTesting(TriState.TRUE);
                    settings.updateHeaderPaneFocusability();
                    assertEquals(View.VISIBLE, headerGroup.getVisibility());
                    assertEquals(
                            ViewGroup.FOCUS_AFTER_DESCENDANTS,
                            headerGroup.getDescendantFocusability());
                    assertEquals(
                            View.IMPORTANT_FOR_ACCESSIBILITY_AUTO,
                            headerGroup.getImportantForAccessibility());
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testEmptyBackStack_InTwoColumnMode_EnsuresInitialDetailFragment() {
        FeatureOverrides.enable(ChromeFeatureList.SETTINGS_IN_TAB);
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setIsTwoColumnForTesting(TriState.TRUE);

                    addSettingsInTab(activity, android.R.id.content, settings);

                    // Open a detail fragment with addToBackStack=true.
                    settings.showDetailFragment(new TestFragment(), true, null);
                    settings.getChildFragmentManager().executePendingTransactions();
                    assertEquals(1, settings.getChildFragmentManager().getBackStackEntryCount());

                    // Pop the back stack so entry count becomes 0.
                    settings.getChildFragmentManager().popBackStackImmediate();
                    assertEquals(0, settings.getChildFragmentManager().getBackStackEntryCount());

                    // The initial detail fragment should be re-populated in two-column mode.
                    assertNotNull(
                            "Detail fragment should be present in two-column mode when back stack"
                                    + " is empty",
                            settings.getChildFragmentManager()
                                    .findFragmentById(R.id.preferences_detail));
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testEmptyBackStack_InSingleColumnMode_ClosesSlidingPaneAndClearsTitles() {
        FeatureOverrides.enable(ChromeFeatureList.SETTINGS_IN_TAB);
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        final TestMultiColumnSettings[] settingsHolder = new TestMultiColumnSettings[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    DisplayMetrics metrics = activity.getResources().getDisplayMetrics();
                    int narrowWidth =
                            (int)
                                    TypedValue.applyDimension(
                                            TypedValue.COMPLEX_UNIT_DIP, 400, metrics);
                    FrameLayout container = new FrameLayout(activity);
                    container.setId(View.generateViewId());
                    activity.setContentView(
                            container,
                            new ViewGroup.LayoutParams(
                                    narrowWidth, ViewGroup.LayoutParams.MATCH_PARENT));

                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    settingsHolder[0] = settings;
                    settings.setIsTwoColumnForTesting(TriState.FALSE);

                    addSettingsInTab(activity, container.getId(), settings);
                });

        // Wait for the layout and measure pass to complete so SlidingPaneLayout evaluates
        // isSlideable() with the narrow container width.
        CriteriaHelper.pollUiThread(
                () -> settingsHolder[0].getSlidingPaneLayout().isSlideable(),
                "SlidingPaneLayout should become slideable with narrow container");

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = settingsHolder[0];
                    // Open a detail fragment with addToBackStack=true.
                    settings.showDetailFragment(new TestFragment(), true, null);
                    settings.getChildFragmentManager().executePendingTransactions();
                });

        // Wait for the detail pane to slide open.
        CriteriaHelper.pollUiThread(
                () -> settingsHolder[0].getSlidingPaneLayout().isOpen(),
                "SlidingPaneLayout should open when detail fragment is shown");

        // The resumed detail fragment is tracked so it can be shown in the breadcrumb.
        CriteriaHelper.pollUiThread(
                () -> settingsHolder[0].getTitles().size() == 1,
                "Detail fragment title should be tracked");

        // The header is hidden while the detail pane covers it.
        CriteriaHelper.pollUiThread(
                () ->
                        settingsHolder[0]
                                        .requireView()
                                        .findViewById(R.id.preferences_header)
                                        .getVisibility()
                                == View.INVISIBLE,
                "Header should be hidden behind the open detail pane");

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            1,
                            settingsHolder[0].getChildFragmentManager().getBackStackEntryCount());
                    // Pop the back stack so entry count becomes 0.
                    settingsHolder[0].getChildFragmentManager().popBackStackImmediate();
                    assertEquals(
                            0,
                            settingsHolder[0].getChildFragmentManager().getBackStackEntryCount());
                });

        // In single-column mode, SlidingPaneLayout should close when detail is popped.
        CriteriaHelper.pollUiThread(
                () -> !settingsHolder[0].getSlidingPaneLayout().isOpen(),
                "SlidingPaneLayout closes when detail fragment is popped in single-column mode");

        // The header is visible again once the detail pane closes.
        CriteriaHelper.pollUiThread(
                () ->
                        settingsHolder[0]
                                        .requireView()
                                        .findViewById(R.id.preferences_header)
                                        .getVisibility()
                                == View.VISIBLE,
                "Header should be visible after the detail pane closes");

        // The detail pane is empty, so no title may remain. Stale titles used to crash
        // MultiColumnTitleUpdater.initTitlesList(). See https://crbug.com/559531378
        CriteriaHelper.pollUiThread(
                () -> settingsHolder[0].getTitles().isEmpty(),
                "Titles should be cleared once the detail pane is empty");
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testOnCreateInitialDetailFragment_withInitialUrl() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.SETTINGS_IN_TAB)
                .enable(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
                .apply();
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    // Stands in for FragmentDependencyProvider, which the test host lacks.
                    settings.setProfile(Mockito.mock(Profile.class));
                    settings.setInitialUrl(
                            "chrome://settings/siteDetails?site=https%3A%2F%2Fgoogle.com");

                    addSettingsInTab(activity, android.R.id.content, settings);

                    Fragment detailFragment = settings.onCreateInitialDetailFragment();
                    assertNotNull(
                            "Detail fragment should be instantiated for initial subpage URL",
                            detailFragment);
                    assertTrue(
                            "Detail fragment should be SingleWebsiteSettings instance",
                            detailFragment instanceof SingleWebsiteSettings);
                    assertNotNull(detailFragment.getArguments());
                    assertEquals(
                            WebsiteAddress.create("https://google.com"),
                            detailFragment
                                    .getArguments()
                                    .getSerializable(SingleWebsiteSettings.EXTRA_SITE_ADDRESS));
                    assertNull(
                            "Initial URL should be cleared after being consumed",
                            settings.getInitialUrl());
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testOnPreferenceStartFragment_delegatesToSettingsNavigation() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.SETTINGS_IN_TAB)
                .enable(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
                .apply();
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SettingsNavigation mockNavigation = Mockito.mock(SettingsNavigation.class);
                    SettingsNavigationFactory.setInstanceForTesting(mockNavigation);

                    MultiColumnSettings settings = new TestMultiColumnSettings();
                    addSettingsInTab(activity, android.R.id.content, settings);

                    Preference preference = new Preference(settings.requireContext());
                    preference.setFragment(TestFragment.class.getName());
                    Bundle extras = preference.getExtras();
                    extras.putString("test_key", "test_value");

                    PreferenceFragmentCompat caller = Mockito.mock(PreferenceFragmentCompat.class);
                    boolean handled = settings.onPreferenceStartFragment(caller, preference);

                    assertTrue("Preference start fragment should be handled", handled);
                    Mockito.verify(mockNavigation)
                            .startSettings(settings.getContext(), TestFragment.class, extras);
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testOnPreferenceStartFragment_urlNavDisabled_fallsBackToParent() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.SETTINGS_IN_TAB)
                .disable(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
                .apply();
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SettingsNavigation mockNavigation = Mockito.mock(SettingsNavigation.class);
                    SettingsNavigationFactory.setInstanceForTesting(mockNavigation);

                    MultiColumnSettings settings = new TestMultiColumnSettings();
                    addSettingsInTab(activity, android.R.id.content, settings);

                    Preference preference = new Preference(settings.requireContext());
                    preference.setFragment(TestFragment.class.getName());

                    PreferenceFragmentCompat caller = Mockito.mock(PreferenceFragmentCompat.class);
                    settings.onPreferenceStartFragment(caller, preference);

                    Mockito.verifyNoInteractions(mockNavigation);
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testOnPreferenceStartFragment_nullFragment_fallsBackToParent() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.SETTINGS_IN_TAB)
                .enable(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
                .apply();
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SettingsNavigation mockNavigation = Mockito.mock(SettingsNavigation.class);
                    SettingsNavigationFactory.setInstanceForTesting(mockNavigation);

                    MultiColumnSettings settings = new TestMultiColumnSettings();
                    addSettingsInTab(activity, android.R.id.content, settings);

                    Preference preference = new Preference(settings.requireContext());
                    preference.setFragment(null);

                    PreferenceFragmentCompat caller = Mockito.mock(PreferenceFragmentCompat.class);
                    boolean handled = settings.onPreferenceStartFragment(caller, preference);

                    assertFalse("Null fragment should not be handled by URL navigation", handled);
                    Mockito.verifyNoInteractions(mockNavigation);
                });
    }

    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testOnPreferenceStartFragment_invalidFragmentClass_fallsBackToParent() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.SETTINGS_IN_TAB)
                .enable(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
                .apply();
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SettingsNavigation mockNavigation = Mockito.mock(SettingsNavigation.class);
                    SettingsNavigationFactory.setInstanceForTesting(mockNavigation);

                    MultiColumnSettings settings = new TestMultiColumnSettings();
                    addSettingsInTab(activity, android.R.id.content, settings);

                    Preference preference = new Preference(settings.requireContext());
                    preference.setFragment("invalid.fragment.class.Name");

                    PreferenceFragmentCompat caller = Mockito.mock(PreferenceFragmentCompat.class);
                    settings.onPreferenceStartFragment(caller, preference);

                    Mockito.verifyNoInteractions(mockNavigation);
                });
    }

    /**
     * Regression test for crbug.com/596046011: under URL navigation every page replaces the detail
     * fragment, so sub-pages have to be told apart from the pages of main menu rows by something
     * other than the fragment back stack.
     */
    @Test
    @SmallTest
    @Restriction({DeviceFormFactor.TABLET_OR_DESKTOP})
    public void testIsShowingUrlNavSubPage() {
        FeatureOverrides.newBuilder()
                .enable(ChromeFeatureList.SETTINGS_IN_TAB)
                .enable(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
                .apply();
        mBlankUiActivityTestRule.launchActivity(null);
        BlankUiTestActivity activity = mBlankUiActivityTestRule.getActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TestMultiColumnSettings settings = new TestMultiColumnSettings();
                    settings.setIsTwoColumnForTesting(TriState.TRUE);
                    addSettingsInTab(activity, android.R.id.content, settings);
                    FragmentManager fragmentManager = settings.getChildFragmentManager();

                    // No main menu row opens TestSubPageFragment.
                    settings.showDetailFragment(new TestSubPageFragment(), false, null);
                    fragmentManager.executePendingTransactions();
                    assertTrue(settings.isShowingUrlNavSubPage());

                    // A page on the fragment back stack was not shown by URL navigation. It has
                    // a previous title to go back to instead.
                    settings.showDetailFragment(new TestSubPageFragment(), true, null);
                    fragmentManager.executePendingTransactions();
                    assertFalse(settings.isShowingUrlNavSubPage());

                    // The only row of TestMainSettings opens TestFragment, a top-level page.
                    settings.showDetailFragment(new TestFragment(), false, null);
                    fragmentManager.executePendingTransactions();
                    assertFalse(settings.isShowingUrlNavSubPage());

                    // The same page is a sub-page while the main menu does not show its row,
                    // e.g. because the row moved under another page.
                    var mainSettings =
                            (MainSettings)
                                    fragmentManager.findFragmentById(R.id.preferences_header);
                    mainSettings.getPreferenceScreen().getPreference(0).setVisible(false);
                    assertTrue(settings.isShowingUrlNavSubPage());

                    // Without URL navigation, sub-pages are on the fragment back stack and are
                    // tracked by their titles.
                    FeatureOverrides.disable(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV);
                    assertFalse(settings.isShowingUrlNavSubPage());
                });
    }

    private SettingsActivityInterface startSettings() {
        return mSettingsTestRule.startSettingsActivity();
    }
}
