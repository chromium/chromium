// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.LinearLayout;

import androidx.appcompat.widget.Toolbar;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.fragment.app.FragmentTransaction;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.IntentUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncher;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherImpl;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.init.AsyncInitializationActivity;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.settings.search.SettingsIndexDataHolder;
import org.chromium.chrome.browser.settings.search.SettingsSearchCoordinator;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.search.PreferenceParser;
import org.chromium.components.browser_ui.settings.search.SettingsIndexData;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Function;

/** Unit tests for {@link SettingsPageFragmentDelegateImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
@Config(qualifiers = "sw600dp")
public class SettingsPageFragmentDelegateImplTest {
    /**
     * Concrete subclass of {@link AsyncInitializationActivity} that supplies test doubles for
     * lifecycle/fragment/dialog dependencies and delegates {@link #findViewById} to {@link
     * #mContentRoot} without attaching it as the Activity content view during initialization.
     */
    private static class TestActivity extends AsyncInitializationActivity {
        private final SettableMonotonicObservableSupplier<ModalDialogManager>
                mModalDialogManagerSupplier = ObservableSuppliers.createMonotonic();
        private ActivityLifecycleDispatcher mLifecycleDispatcher;
        private FragmentManager mFragmentManager;
        private Bundle mSavedInstanceState;
        private View mContentRoot;
        private boolean mOnBackPressedCalled;

        @Override
        protected void triggerLayoutInflation() {}

        @Override
        @SuppressWarnings("MissingSuperCall")
        public void onBackPressed() {
            mOnBackPressedCalled = true;
        }

        @Override
        public boolean shouldStartGpuProcess() {
            return false;
        }

        @Override
        protected OneshotSupplier<ProfileProvider> createProfileProvider() {
            return null;
        }

        @Override
        public ActivityLifecycleDispatcher getLifecycleDispatcher() {
            return mLifecycleDispatcher;
        }

        @Override
        public FragmentManager getSupportFragmentManager() {
            return mFragmentManager;
        }

        @Override
        public Bundle getSavedInstanceState() {
            return mSavedInstanceState;
        }

        @Override
        public MonotonicObservableSupplier<ModalDialogManager> getModalDialogManagerSupplier() {
            return mModalDialogManagerSupplier;
        }

        @Override
        public <T extends View> T findViewById(int id) {
            if (mContentRoot != null) {
                T view = mContentRoot.findViewById(id);
                if (view != null) return view;
            }
            return super.findViewById(id);
        }
    }

    private static final int TAB_ID = 123;
    private static final int CONTAINER_ID = R.id.settings_content;
    private static final String EXPECTED_TAG = "settings_native_page_" + TAB_ID;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private ActivityLifecycleDispatcher mLifecycleDispatcher;
    @Mock private FragmentManager mFragmentManager;
    @Mock private FragmentTransaction mFragmentTransaction;
    @Mock private Profile mProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ActivityResultTracker mActivityResultTracker;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private SettingsHostFragment mMockSettingsHostFragment;
    @Mock private MultiColumnSettings mMultiColumnSettings;
    @Mock private Tab mTab;
    @Mock private Function<View, EdgeToEdgePadAdjuster> mPadAdjusterGenerator;
    @Mock private EdgeToEdgePadAdjuster mPadAdjuster;

    private TestActivity mActivity;
    private ViewGroup mContainerView;
    private FrameLayout mFragmentView;
    private SettingsPageFragmentDelegateImpl mDelegate;
    private SettingsNavigation mHostSettingsNavigation;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).get();
        mActivity.setTheme(R.style.Theme_Chromium_TabbedMode);
        mActivity.mLifecycleDispatcher = mLifecycleDispatcher;
        mActivity.mFragmentManager = mFragmentManager;
        mActivity.mModalDialogManagerSupplier.set(mModalDialogManager);

        mContainerView = new FrameLayout(mActivity);
        mContainerView.setId(CONTAINER_ID);
        mActivity.mContentRoot = mContainerView;

        mFragmentView = new FrameLayout(mActivity);
        LinearLayout titleContainer = new LinearLayout(mActivity);
        titleContainer.setId(R.id.settings_title_in_detailed_pane);
        mFragmentView.addView(titleContainer);

        when(mFragmentManager.findFragmentByTag(EXPECTED_TAG))
                .thenReturn(mMockSettingsHostFragment);
        when(mFragmentManager.beginTransaction()).thenReturn(mFragmentTransaction);
        when(mFragmentTransaction.add(any(Fragment.class), anyString()))
                .thenReturn(mFragmentTransaction);
        when(mFragmentTransaction.remove(any(Fragment.class))).thenReturn(mFragmentTransaction);

        SettingsContainmentHelper mockContainmentHelper = mock(SettingsContainmentHelper.class);
        when(mMockSettingsHostFragment.getContainmentHelper()).thenReturn(mockContainmentHelper);
        when(mMockSettingsHostFragment.containsChild(mMultiColumnSettings)).thenReturn(true);
        when(mMockSettingsHostFragment.getMultiColumnSettings()).thenReturn(mMultiColumnSettings);
        // Let the mock host remember its navigation, which tells who it is bound to.
        doAnswer(
                        invocation -> {
                            mHostSettingsNavigation = invocation.getArgument(0);
                            return null;
                        })
                .when(mMockSettingsHostFragment)
                .setSettingsNavigation(any());
        when(mMockSettingsHostFragment.getSettingsNavigation())
                .thenAnswer(invocation -> mHostSettingsNavigation);
        when(mTab.getId()).thenReturn(TAB_ID);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        mDelegate =
                new SettingsPageFragmentDelegateImpl(
                        mActivity,
                        mProfile,
                        mWindowAndroid,
                        mActivityResultTracker,
                        mSnackbarManager,
                        mBottomSheetController,
                        mModalDialogManager,
                        mTab);
    }

    @After
    public void tearDown() {
        SettingsIndexDataHolder.resetForTesting();
    }

    /**
     * Triggers the fragment view created lifecycle callback for the multi-column settings fragment.
     */
    private void triggerFragmentViewCreated() {
        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(true));
        for (FragmentManager.FragmentLifecycleCallbacks callback : callbackCaptor.getAllValues()) {
            callback.onFragmentViewCreated(
                    mFragmentManager, mMultiColumnSettings, mFragmentView, null);
        }
    }

    @Test
    public void testInitSettings_registersDependencyProviderAndAddsFragment() {
        when(mFragmentManager.findFragmentByTag(EXPECTED_TAG)).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        // Verify FragmentDependencyProvider is not registered on mFragmentManager.
        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(true));
        for (FragmentManager.FragmentLifecycleCallbacks callback : callbackCaptor.getAllValues()) {
            assertFalse(
                    "Lifecycle callbacks should not include FragmentDependencyProvider",
                    callback instanceof FragmentDependencyProvider);
        }

        // Verify fragment creation and addition with dependency provider set.
        ArgumentCaptor<SettingsHostFragment> hostCaptor =
                ArgumentCaptor.forClass(SettingsHostFragment.class);
        verify(mFragmentTransaction).add(hostCaptor.capture(), eq(EXPECTED_TAG));
        assertNotNull(
                "Dependency provider should be set on host fragment before transaction",
                hostCaptor.getValue().getDependencyProviderForTesting());
        verify(mFragmentTransaction).commitAllowingStateLoss();
    }

    @Test
    public void testInitSettings_removesSheetAndDialogContainers() {
        when(mFragmentManager.findFragmentByTag(EXPECTED_TAG)).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        View inflatedSettingsView = mContainerView.getChildAt(0);
        assertNotNull(inflatedSettingsView);

        // Settings in a tab uses the bottom sheet and dialog containers from ChromeTabbedActivity,
        // not its own.
        assertNull(inflatedSettingsView.findViewById(R.id.sheet_container));
        assertNull(inflatedSettingsView.findViewById(R.id.dialog_container));
    }

    @Test
    public void testInitSettings_setsTopPaddingOnAppBarLayout() {
        when(mFragmentManager.findFragmentByTag(EXPECTED_TAG)).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        View inflatedSettingsView = mContainerView.getChildAt(0);
        assertNotNull(inflatedSettingsView);
        View appBarLayout = inflatedSettingsView.findViewById(R.id.app_bar_layout);
        assertNotNull(appBarLayout);
        int expectedTopPadding =
                ApplicationProvider.getApplicationContext()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.settings_top_padding);
        assertEquals(expectedTopPadding, appBarLayout.getPaddingTop());
    }

    @Test
    public void testInitSettings_inflatesSettingsViewWithChromiumSettingsTheme() {
        when(mFragmentManager.findFragmentByTag(EXPECTED_TAG)).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        View inflatedSettingsView = mContainerView.getChildAt(0);
        assertNotNull(inflatedSettingsView);
        TypedValue tv = new TypedValue();
        assertTrue(
                "Inflated settings view context theme should resolve preferenceTheme attribute",
                inflatedSettingsView
                        .getContext()
                        .getTheme()
                        .resolveAttribute(R.attr.preferenceTheme, tv, true));
    }

    @Test
    public void testInitSettings_reusesExistingFragment() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        // Verify we registered the callback but did NOT add a new fragment
        verify(mFragmentManager, atLeastOnce()).registerFragmentLifecycleCallbacks(any(), eq(true));
        verify(mFragmentTransaction, never()).add(anyInt(), any(), anyString());
    }

    @Test
    public void testDestroySettings_unregistersCallbacksAndRemovesFragment() {
        when(mFragmentManager.findFragmentByTag(EXPECTED_TAG)).thenReturn(null);

        // Initialize first so the delegate has callbacks and fragment references.
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        // Retrieve the registered callbacks to verify they get unregistered.
        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(true));

        mDelegate.destroySettings();

        // Verify unregistration for all registered callbacks.
        for (FragmentManager.FragmentLifecycleCallbacks callback : callbackCaptor.getAllValues()) {
            verify(mFragmentManager).unregisterFragmentLifecycleCallbacks(callback);
        }

        // Verify fragment removal.
        verify(mFragmentTransaction).remove(any(SettingsHostFragment.class));

        // Verify commits, 1 for init, 1 for destroy.
        verify(mFragmentTransaction, Mockito.times(2)).commitAllowingStateLoss();
    }

    @Test
    public void testGetMainFragment() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        Fragment mockFragment = mock(Fragment.class);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getMainFragment()).thenReturn(mockFragment);

        assertEquals(mockFragment, mDelegate.getMainFragment());
    }

    @Test
    public void testGetMultiColumnSettings() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getMultiColumnSettings()).thenReturn(mMultiColumnSettings);

        assertEquals(mMultiColumnSettings, mDelegate.getMultiColumnSettings());
    }

    @Test
    public void testGetHelpAndFeedbackLauncher() {
        HelpAndFeedbackLauncher launcher = mDelegate.getHelpAndFeedbackLauncher();
        assertNotNull(launcher);
        assertTrue(launcher instanceof HelpAndFeedbackLauncherImpl);
    }

    @Test
    public void testInitSettings_createsTitleUpdater() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        triggerFragmentViewCreated();

        ArgumentCaptor<MultiColumnTitleUpdater> observerCaptor =
                ArgumentCaptor.forClass(MultiColumnTitleUpdater.class);
        verify(mMultiColumnSettings).addObserver(observerCaptor.capture());
        MultiColumnTitleUpdater titleUpdater = observerCaptor.getValue();
        assertNotNull(titleUpdater);

        // Observer removal is tested in the next test.
    }

    @Test
    public void testDestroySettings_destroysTitleUpdater() {
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        triggerFragmentViewCreated();

        ArgumentCaptor<MultiColumnTitleUpdater> observerCaptor =
                ArgumentCaptor.forClass(MultiColumnTitleUpdater.class);
        verify(mMultiColumnSettings).addObserver(observerCaptor.capture());
        MultiColumnTitleUpdater titleUpdater = observerCaptor.getValue();
        assertNotNull(titleUpdater);

        mDelegate.destroySettings();
        verify(mMultiColumnSettings).removeObserver(titleUpdater);
    }

    @Test
    public void
            testInitSettings_withSavedInstanceState_passesInitialBreadcrumbPathToTitleUpdater() {
        Bundle savedState = new Bundle();
        ArrayList<SettingsIndexData.Entry> entries =
                new ArrayList<>(
                        List.of(
                                new SettingsIndexData.Entry.Builder(
                                                "uuid1", "key1", "Title 1", "FragmentClass1")
                                        .build()));
        savedState.putParcelableArrayList(
                SettingsBreadcrumbUtil.KEY_INITIAL_BREADCRUMB_PATH, entries);
        mActivity.mSavedInstanceState = savedState;

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        triggerFragmentViewCreated();

        ArgumentCaptor<MultiColumnTitleUpdater> captor =
                ArgumentCaptor.forClass(MultiColumnTitleUpdater.class);
        verify(mMultiColumnSettings).addObserver(captor.capture());
        assertEquals("key1", captor.getValue().getInitialBreadcrumbPathForTesting().get(0).key);
    }

    @Test
    public void testInitSettings_withIntent_passesInitialBreadcrumbPathToTitleUpdater() {
        SettingsIndexData indexData = SettingsIndexDataHolder.getForProfile(mProfile);
        indexData.resetNeedsIndexing();

        String mainSettings = "org.chromium.chrome.browser.settings.MainSettings";
        String child1 = "Child1Fragment";
        String child2 = "Child2Fragment";

        String id1 = PreferenceParser.createUniqueId(mainSettings, "key1");
        String id2 = PreferenceParser.createUniqueId(child1, "key2");

        // Set up settings path root -> child1 -> child2.
        SettingsIndexData.Entry entry1 =
                new SettingsIndexData.Entry.Builder(id1, "key1", "Title 1", mainSettings)
                        .setFragment(child1)
                        .build();
        SettingsIndexData.Entry entry2 =
                new SettingsIndexData.Entry.Builder(id2, "key2", "Title 2", child1)
                        .setFragment(child2)
                        .build();

        indexData.addEntry(id1, entry1);
        indexData.addEntry(id2, entry2);

        Intent intent = new Intent();
        intent.setPackage(mActivity.getPackageName());
        intent.setData(Uri.parse(UrlConstants.SETTINGS_URL));
        intent.putExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, child2);
        IntentUtils.addTrustedIntentExtras(intent);
        mActivity.setIntent(intent);
        mActivity.mSavedInstanceState = null;

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        triggerFragmentViewCreated();

        ArgumentCaptor<MultiColumnTitleUpdater> captor =
                ArgumentCaptor.forClass(MultiColumnTitleUpdater.class);
        verify(mMultiColumnSettings).addObserver(captor.capture());
        List<SettingsIndexData.Entry> path = captor.getValue().getInitialBreadcrumbPathForTesting();
        assertNotNull(path);
        // The path contains 2 keys because the full settings path is root -> child1 -> child2.
        assertEquals(2, path.size());
        assertEquals("key1", path.get(0).key);
        assertEquals("key2", path.get(1).key);
    }

    @Test
    public void testInitSettings_withUntrustedIntent_ignoresInitialBreadcrumbPath() {
        SettingsIndexData indexData = SettingsIndexDataHolder.getForProfile(mProfile);
        indexData.resetNeedsIndexing();

        String mainSettings = "org.chromium.chrome.browser.settings.MainSettings";
        String child1 = "Child1Fragment";
        String child2 = "Child2Fragment";

        String id1 = PreferenceParser.createUniqueId(mainSettings, "key1");
        String id2 = PreferenceParser.createUniqueId(child1, "key2");

        SettingsIndexData.Entry entry1 =
                new SettingsIndexData.Entry.Builder(id1, "key1", "Title 1", mainSettings)
                        .setFragment(child1)
                        .build();
        SettingsIndexData.Entry entry2 =
                new SettingsIndexData.Entry.Builder(id2, "key2", "Title 2", child1)
                        .setFragment(child2)
                        .build();

        indexData.addEntry(id1, entry1);
        indexData.addEntry(id2, entry2);

        Intent intent = new Intent();
        intent.setData(Uri.parse(UrlConstants.SETTINGS_URL));
        intent.putExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, child2);
        mActivity.setIntent(intent);
        mActivity.mSavedInstanceState = null;

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        triggerFragmentViewCreated();

        ArgumentCaptor<MultiColumnTitleUpdater> captor =
                ArgumentCaptor.forClass(MultiColumnTitleUpdater.class);
        verify(mMultiColumnSettings).addObserver(captor.capture());
        assertNull(captor.getValue().getInitialBreadcrumbPathForTesting());
    }

    @Test
    public void testOnSaveInstanceState_savesInitialBreadcrumbPath() {
        Bundle savedState = new Bundle();
        ArrayList<SettingsIndexData.Entry> entries =
                new ArrayList<>(
                        List.of(
                                new SettingsIndexData.Entry.Builder(
                                                "uuid1", "key1", "Title 1", "FragmentClass1")
                                        .build()));
        savedState.putParcelableArrayList(
                SettingsBreadcrumbUtil.KEY_INITIAL_BREADCRUMB_PATH, entries);
        mActivity.mSavedInstanceState = savedState;

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        Bundle outState = new Bundle();
        mDelegate.onSaveInstanceState(outState);
        List<SettingsIndexData.Entry> restored =
                SettingsBreadcrumbUtil.getInitialBreadcrumbPath(outState);
        assertNotNull(restored);
        assertEquals("key1", restored.get(0).key);
    }

    @Test
    public void testIsTwoColumnSettingsVisible() {
        // Setup mSettingsHostFragment.
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);

        // Case 1: getMultiColumnSettings() is null.
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(null);
        assertFalse(mDelegate.isTwoColumnSettingsVisible());

        // Case 2: getMultiColumnSettings() is non-null and not two column.
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.isTwoColumn()).thenReturn(false);
        assertFalse(mDelegate.isTwoColumnSettingsVisible());

        // Case 3: getMultiColumnSettings() is non-null and two column.
        when(mMultiColumnSettings.isTwoColumn()).thenReturn(true);
        assertTrue(mDelegate.isTwoColumnSettingsVisible());
    }

    @Test
    public void testFinishCurrentSettings() {
        // Setup mSettingsHostFragment.
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        Fragment fragment = mock(Fragment.class);

        // Ensure mSettingsHostFragment is attached to activity.
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        mDelegate.finishCurrentSettings(fragment);
        verify(mMockSettingsHostFragment).finishCurrentSettings(fragment);
    }

    @Test
    public void testInitSettings_createsSearchCoordinator() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        // Capture all registered FragmentLifecycleCallbacks.
        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(true));

        // Run the view creation callback for all registered callbacks.
        for (FragmentManager.FragmentLifecycleCallbacks callback : callbackCaptor.getAllValues()) {
            callback.onFragmentViewCreated(
                    mFragmentManager, mMultiColumnSettings, mFragmentView, null);
        }

        // Verify that the search coordinator was created and registered as an observer of
        // MultiColumnSettings.
        SettingsSearchCoordinator searchCoordinator = mDelegate.getSearchCoordinator();
        assertNotNull(searchCoordinator);
        verify(mMultiColumnSettings).addObserver(searchCoordinator);
    }

    @Test
    public void testDestroySettings_destroysSearchCoordinator() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        // Capture lifecycle callbacks.
        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(true));

        // Set up mocks.
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);

        // Trigger view creation.
        for (FragmentManager.FragmentLifecycleCallbacks callback : callbackCaptor.getAllValues()) {
            callback.onFragmentViewCreated(
                    mFragmentManager, mMultiColumnSettings, mFragmentView, null);
        }

        SettingsSearchCoordinator searchCoordinator = mDelegate.getSearchCoordinator();
        assertNotNull(searchCoordinator);

        // Destroy settings.
        mDelegate.destroySettings();

        // Verify that the observer was removed and onCreateView runnable was cleared.
        verify(mMultiColumnSettings).removeObserver(searchCoordinator);
        verify(mMultiColumnSettings).setOnCreateViewRunnable(null);
    }

    @Test
    public void testInitSettings_reusesExistingRestoredSettingsHostFragment() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        verify(mFragmentTransaction, never()).add(anyInt(), any(), anyString());
        verify(mMockSettingsHostFragment).setDependencyProvider(any());
    }

    @Test
    public void testInitSettings_withMultiColumn_initializesTitleUpdaterAndSearchCoordinator() {
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getView()).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(true));

        for (FragmentManager.FragmentLifecycleCallbacks callback : callbackCaptor.getAllValues()) {
            callback.onFragmentViewCreated(
                    mFragmentManager, mMultiColumnSettings, mFragmentView, null);
        }

        verify(mMultiColumnSettings, atLeastOnce()).addObserver(any(MultiColumnTitleUpdater.class));
        SettingsSearchCoordinator searchCoordinator = mDelegate.getSearchCoordinator();
        assertNotNull(searchCoordinator);
        verify(mMultiColumnSettings, atLeastOnce()).addObserver(searchCoordinator);
    }

    @Test
    public void testTitleUpdaterLifecycleCallbacks_unregistersAfterViewCreated() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(true));

        for (FragmentManager.FragmentLifecycleCallbacks callback : callbackCaptor.getAllValues()) {
            callback.onFragmentViewCreated(
                    mFragmentManager, mMultiColumnSettings, mFragmentView, null);
        }

        // Verify that callbacks unregister themselves upon view creation.
        verify(mFragmentManager, atLeastOnce())
                .unregisterFragmentLifecycleCallbacks(
                        any(FragmentManager.FragmentLifecycleCallbacks.class));
    }

    @Test
    public void testOnHeaderLayoutUpdated_updatesNavigationIcon() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        Toolbar toolbar = mContainerView.findViewById(R.id.action_bar);
        assertNotNull(toolbar);

        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);

        // Two-column mode -> app icon navigation icon and description.
        when(mMultiColumnSettings.isTwoColumn()).thenReturn(true);
        mDelegate.onHeaderLayoutUpdated();
        assertEquals(
                ApplicationProvider.getApplicationContext().getString(R.string.app_name),
                toolbar.getNavigationContentDescription());

        // Single-column mode + main settings -> app icon navigation icon and description.
        when(mMultiColumnSettings.isTwoColumn()).thenReturn(false);
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        mDelegate.onHeaderLayoutUpdated();
        assertEquals(
                ApplicationProvider.getApplicationContext().getString(R.string.app_name),
                toolbar.getNavigationContentDescription());

        // Single-column mode + detail settings -> back button navigation icon and description.
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(true);
        mDelegate.onHeaderLayoutUpdated();
        assertEquals(
                ApplicationProvider.getApplicationContext().getString(R.string.back),
                toolbar.getNavigationContentDescription());
    }

    @Test
    public void testInitSettings_setsNavigationIconSynchronously() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        Toolbar toolbar = mContainerView.findViewById(R.id.action_bar);
        assertNotNull(toolbar);

        // Verify navigation icon is immediately set when top-level main settings is initialized.
        // It doesn't wait for async tasks.
        assertEquals(
                ApplicationProvider.getApplicationContext().getString(R.string.app_name),
                toolbar.getNavigationContentDescription());
    }

    @Test
    public void testInitSettings_onActivityRestart_doesNotFocusBackButton() {
        // Regression test for crbug.com/556140901: when the Activity restarts (e.g. changing theme)
        // while a detail subpage is open, the back button is set up before the toolbar reaches the
        // screen, so it should be displayed without forcing focus onto it. View focus stands in for
        // screen reader focus here, because both are requested together.
        when(mMockSettingsHostFragment.getSavedInstanceState()).thenReturn(new Bundle());
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.isTwoColumn()).thenReturn(false);
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(true);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        Activity hostActivity = Robolectric.buildActivity(Activity.class).setup().get();
        hostActivity.setContentView(mContainerView);

        Toolbar toolbar = mContainerView.findViewById(R.id.action_bar);
        assertNotNull(toolbar);
        assertEquals(
                ApplicationProvider.getApplicationContext().getString(R.string.back),
                toolbar.getNavigationContentDescription());

        triggerFragmentViewCreated();
        mDelegate.onHeaderLayoutUpdated();
        mDelegate.onTitleUpdated();

        View navigationButton = null;
        for (int i = 0; i < toolbar.getChildCount(); i++) {
            View child = toolbar.getChildAt(i);
            if (child instanceof android.widget.ImageButton) {
                navigationButton = child;
                break;
            }
        }
        assertNotNull(navigationButton);
        assertFalse(navigationButton.isFocused());

        // Subsequent navigation from main settings to a subpage should focus the back button.
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);
        mDelegate.onHeaderLayoutUpdated();
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(true);
        mDelegate.onHeaderLayoutUpdated();
        assertTrue(navigationButton.isFocused());
    }

    @Test
    public void testUpdateNavigationIcon_singleColumnInSearch_hidesNavigationIcon() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        Toolbar toolbar = mContainerView.findViewById(R.id.action_bar);
        assertNotNull(toolbar);

        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.isTwoColumn()).thenReturn(false);
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(false);

        // Before search: Chrome logo is shown.
        mDelegate.onHeaderLayoutUpdated();
        assertEquals(
                ApplicationProvider.getApplicationContext().getString(R.string.app_name),
                toolbar.getNavigationContentDescription());

        // When search coordinator indicates navigation icon should be hidden (single-column in
        // search mode):
        SettingsSearchCoordinator mockSearchCoordinator = mock(SettingsSearchCoordinator.class);
        when(mockSearchCoordinator.shouldShowNavigationIcon()).thenReturn(false);
        mDelegate.setSearchCoordinatorForTesting(mockSearchCoordinator);

        // During slide animation / header updates while in search mode, navigation icon must stay
        // hidden.
        mDelegate.onSlideStateUpdated(MultiColumnSettings.SlideState.OPENING);
        assertNull(toolbar.getNavigationIcon());

        mDelegate.onHeaderLayoutUpdated();
        assertNull(toolbar.getNavigationIcon());

        mDelegate.onTitleUpdated();
        assertNull(toolbar.getNavigationIcon());
    }

    @Test
    public void testInitSettings_registersSelfAsMultiColumnSettingsObserver() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(true));

        for (FragmentManager.FragmentLifecycleCallbacks callback : callbackCaptor.getAllValues()) {
            callback.onFragmentViewCreated(
                    mFragmentManager, mMultiColumnSettings, mFragmentView, null);
        }

        verify(mMultiColumnSettings).addObserver(mDelegate);

        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);

        mDelegate.destroySettings();
        verify(mMultiColumnSettings).removeObserver(mDelegate);
    }

    @Test
    public void testInitSettings_registersSaveInstanceStateObserver() {
        when(mFragmentManager.findFragmentByTag(EXPECTED_TAG)).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        verify(mLifecycleDispatcher).register(mDelegate);
    }

    @Test
    public void testDestroySettings_unregistersSaveInstanceStateObserver() {
        when(mFragmentManager.findFragmentByTag(EXPECTED_TAG)).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        mDelegate.destroySettings();

        verify(mLifecycleDispatcher).unregister(mDelegate);
    }

    @Test
    public void testHandleBackPress_multiColumnSettingsBackStack() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(1);

        // Ensure layout updates are handled before processing the back press.
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(BackPressResult.SUCCESS, mDelegate.handleBackPress());
        verify(mMultiColumnSettings).popBackStack();
    }

    @Test
    public void testHandleBackPress_settingsHostFragmentBackStack() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(null);
        when(mMockSettingsHostFragment.getBackStackEntryCount()).thenReturn(1);

        // Ensure layout updates are handled before processing the back press.
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(BackPressResult.SUCCESS, mDelegate.handleBackPress());
        verify(mMockSettingsHostFragment).popBackStack();
    }

    @Test
    public void testHandleBackPress_cannotHandle() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(0);

        // Ensure layout updates are handled before processing the back press.
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(BackPressResult.FAILURE, mDelegate.handleBackPress());
    }

    @Test
    public void testHandleBackPress_multiColumnTitleUpdaterSearchOpen() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(1);

        MultiColumnTitleUpdater mockTitleUpdater = mock(MultiColumnTitleUpdater.class);
        when(mockTitleUpdater.handleBackAction()).thenReturn(true);
        mDelegate.setMultiColumnTitleUpdaterForTesting(mockTitleUpdater);

        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(BackPressResult.SUCCESS, mDelegate.handleBackPress());
        verify(mockTitleUpdater).handleBackAction();
        // Back stack should not be popped when search consumed the back press.
        verify(mMultiColumnSettings, never()).popBackStack();
    }

    @Test
    public void testUpdateBackPressState() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);

        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(0);
        mDelegate.onHeaderLayoutUpdated();
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(mDelegate.getHandleBackPressChangedSupplier().get());

        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(1);
        mDelegate.onHeaderLayoutUpdated();
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mDelegate.getHandleBackPressChangedSupplier().get());
    }

    @Test
    public void testUpdateBackPressState_multiColumnTitleUpdaterSearchOpen() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(0);

        MultiColumnTitleUpdater mockTitleUpdater = mock(MultiColumnTitleUpdater.class);
        when(mockTitleUpdater.isSearchOpen()).thenReturn(true);
        mDelegate.setMultiColumnTitleUpdaterForTesting(mockTitleUpdater);

        mDelegate.onHeaderLayoutUpdated();
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(mDelegate.getHandleBackPressChangedSupplier().get());
    }

    /** Regression test for crash due to activity recreation. http://crbug.com/542023392 */
    @Test
    public void testInitSettings_withNullContainmentHelper_delaysSearchCoordinatorCreation() {
        SettingsContainmentHelper mockContainmentHelper = mock(SettingsContainmentHelper.class);
        when(mMockSettingsHostFragment.getContainmentHelper()).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        ArgumentCaptor<FragmentManager.FragmentLifecycleCallbacks> callbackCaptor =
                ArgumentCaptor.forClass(FragmentManager.FragmentLifecycleCallbacks.class);
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), anyBoolean());

        for (FragmentManager.FragmentLifecycleCallbacks callback :
                new ArrayList<>(callbackCaptor.getAllValues())) {
            callback.onFragmentViewCreated(
                    mFragmentManager, mMultiColumnSettings, mFragmentView, null);
        }

        // Search coordinator creation is delayed because containmentHelper is null.
        assertNull(mDelegate.getSearchCoordinator());

        // Now mock containmentHelper becoming available upon fragment attachment.
        when(mMockSettingsHostFragment.getContainmentHelper()).thenReturn(mockContainmentHelper);

        // Capture newly registered callbacks (the non-recursive attached listener).
        verify(mFragmentManager, atLeastOnce())
                .registerFragmentLifecycleCallbacks(callbackCaptor.capture(), eq(false));

        for (FragmentManager.FragmentLifecycleCallbacks callback :
                new ArrayList<>(callbackCaptor.getAllValues())) {
            callback.onFragmentAttached(
                    mFragmentManager,
                    mMockSettingsHostFragment,
                    ApplicationProvider.getApplicationContext());
        }

        SettingsSearchCoordinator searchCoordinator = mDelegate.getSearchCoordinator();
        assertNotNull(searchCoordinator);
        verify(mMultiColumnSettings).addObserver(searchCoordinator);
    }

    @Test
    public void testOnHeaderLayoutUpdated_updatesContainment() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        mDelegate.onHeaderLayoutUpdated();
        verify(mMockSettingsHostFragment).updateContainmentForAttachedFragments();
    }

    @Test
    public void testSaveInstanceStateCallback_registeredOnHostFragmentAndClearedOnDestroy() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        verify(mMockSettingsHostFragment).setSaveInstanceStateCallback(any());

        mDelegate.destroySettings();
        verify(mMockSettingsHostFragment).setSaveInstanceStateCallback(null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testDestroySettings_HostAdoptedByNewPage_KeepsHostFragment() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        // A new page for the same tab finds the host by its tag and binds to it.
        var newDelegate =
                new SettingsPageFragmentDelegateImpl(
                        mActivity,
                        mProfile,
                        mWindowAndroid,
                        mActivityResultTracker,
                        mSnackbarManager,
                        mBottomSheetController,
                        mModalDialogManager,
                        mTab);
        newDelegate.initSettings(new FrameLayout(mActivity), "", mPadAdjusterGenerator);

        mDelegate.destroySettings();

        verify(mMockSettingsHostFragment, never()).setSaveInstanceStateCallback(null);
        verify(mFragmentTransaction, never()).remove(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testUpdateForUrl_ShowsFragment() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getView()).thenReturn(mFragmentView);

        mDelegate.updateForUrl("chrome://settings/appearance");

        verify(mMockSettingsHostFragment)
                .showFragment(any(Fragment.class), eq(false), eq((String) null));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testUpdateForUrl_RootUrlClearsInitialUrl() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getView()).thenReturn(mFragmentView);

        mDelegate.updateForUrl("chrome://settings");

        verify(mMockSettingsHostFragment).clearInitialUrl();
        verify(mMockSettingsHostFragment).showFragment(eq(null), eq(false), eq((String) null));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testUpdateForUrl_DefersWhenViewNull() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getView()).thenReturn(null);

        mDelegate.updateForUrl("chrome://settings/appearance");

        verify(mMockSettingsHostFragment).setInitialUrl("chrome://settings/appearance");
        verify(mMockSettingsHostFragment, never())
                .showFragment(any(Fragment.class), anyBoolean(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testUpdateForUrl_WithSearchOpen_LeavesSearchFirst() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getView()).thenReturn(mFragmentView);
        SettingsSearchCoordinator mockSearchCoordinator = mock(SettingsSearchCoordinator.class);
        mDelegate.setSearchCoordinatorForTesting(mockSearchCoordinator);

        mDelegate.updateForUrl("chrome://settings/appearance");

        // Search stands down before the page it is showing is replaced, rather than having the
        // back stack it holds its own pages on purged from under it.
        InOrder inOrder = inOrder(mockSearchCoordinator, mMockSettingsHostFragment);
        inOrder.verify(mockSearchCoordinator).exitSearchIfOpen();
        inOrder.verify(mMockSettingsHostFragment)
                .showFragment(any(Fragment.class), eq(false), eq((String) null));
    }

    /** Regression test for crbug.com/578622279. */
    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testInitSettings_RestoredHostFragment_KeepsRestoredFragments() {
        when(mTab.getUrl()).thenReturn(new GURL(UrlConstants.SETTINGS_URL));
        when(mMockSettingsHostFragment.getSavedInstanceState()).thenReturn(new Bundle());
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getView()).thenReturn(mFragmentView);

        mDelegate.initSettings(mContainerView, UrlConstants.SETTINGS_URL, mPadAdjusterGenerator);

        verify(mMockSettingsHostFragment, never()).showFragment(any(), anyBoolean(), any());

        // Later navigations still apply.
        mDelegate.updateForUrl("chrome://settings/appearance");
        verify(mMockSettingsHostFragment)
                .showFragment(any(Fragment.class), eq(false), eq((String) null));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testInitSettings_LiveHostFragment_AppliesInitialUrl() {
        // A host adopted from a live page in the same activity still has its save callback.
        when(mTab.getUrl()).thenReturn(new GURL("about:blank"));
        when(mMockSettingsHostFragment.getSavedInstanceState()).thenReturn(new Bundle());
        when(mMockSettingsHostFragment.hasSaveInstanceStateCallback()).thenReturn(true);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getView()).thenReturn(mFragmentView);

        mDelegate.initSettings(
                mContainerView, "chrome://settings/appearance", mPadAdjusterGenerator);

        verify(mMockSettingsHostFragment)
                .showFragment(any(Fragment.class), eq(false), eq((String) null));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testHandleBackPress_WithUrlNavEnabled_FallsThroughWhenBackStackEmpty() {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(0);
        when(mMultiColumnSettings.getView()).thenReturn(mFragmentView);

        assertEquals(BackPressResult.FAILURE, mDelegate.handleBackPress());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testHandleBackPress_WithUrlNavEnabled_SingleColumnSubpage_NavigatesUp() {
        showSubpage(/* twoColumn= */ false);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(0);
        mDelegate.onHeaderLayoutUpdated();

        assertTrue(mDelegate.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.SUCCESS, mDelegate.handleBackPress());

        // Going back in the tab's history would leave settings, e.g. for the NTP that the page was
        // opened from with "Edit homepage". https://crbug.com/571791288
        verify(mTab, never()).goBack();
        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mTab).loadUrl(captor.capture());
        assertEquals(UrlConstants.SETTINGS_URL, captor.getValue().getUrl());
        assertTrue(captor.getValue().getShouldReplaceCurrentEntry());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testHandleBackPress_WithUrlNavEnabled_SingleColumnSubpage_PopsBackStackFirst() {
        showSubpage(/* twoColumn= */ false);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(1);

        assertEquals(BackPressResult.SUCCESS, mDelegate.handleBackPress());

        // A page shown on the fragment back stack has no navigation entry of its own.
        verify(mMultiColumnSettings).popBackStack();
        verify(mTab, never()).loadUrl(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testHandleBackPress_WithUrlNavEnabled_TwoColumn_FallsThrough() {
        showSubpage(/* twoColumn= */ true);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(0);
        mDelegate.onHeaderLayoutUpdated();

        // Main settings stays on screen, so back goes back in the tab's history.
        assertFalse(mDelegate.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.FAILURE, mDelegate.handleBackPress());
        verify(mTab, never()).loadUrl(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testHandleBackPress_WithUrlNavDisabled_SingleColumnSubpage_DoesNotNavigateUp() {
        showSubpage(/* twoColumn= */ false);
        when(mMultiColumnSettings.getBackStackEntryCount()).thenReturn(0);

        assertEquals(BackPressResult.FAILURE, mDelegate.handleBackPress());
        verify(mTab, never()).loadUrl(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testBackButton_PressesBack() {
        showSubpage(/* twoColumn= */ false);
        mDelegate.onHeaderLayoutUpdated();

        clickBackButton();

        // The toolbar back button and the system back gesture share handleBackPress().
        assertTrue(mActivity.mOnBackPressedCalled);
    }

    /** Shows a subpage, which has a toolbar back button in single-column layout. */
    private void showSubpage(boolean twoColumn) {
        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getActiveFragment()).thenReturn(mMultiColumnSettings);
        when(mMultiColumnSettings.isTwoColumn()).thenReturn(twoColumn);
        when(mMultiColumnSettings.isLayoutOpen()).thenReturn(true);
    }

    /** Clicks the toolbar back button. */
    private void clickBackButton() {
        Toolbar toolbar = mContainerView.findViewById(R.id.action_bar);
        assertNotNull(toolbar);
        assertEquals(mActivity.getString(R.string.back), toolbar.getNavigationContentDescription());
        for (int i = 0; i < toolbar.getChildCount(); i++) {
            View child = toolbar.getChildAt(i);
            if (child instanceof ImageButton
                    && ((ImageButton) child).getDrawable() == toolbar.getNavigationIcon()) {
                child.performClick();
                return;
            }
        }
        throw new AssertionError("Toolbar has no navigation button.");
    }

    @Test
    public void testEdgeToEdge_appliedToSettingsFragmentRecyclerViewAndDestroyed() {
        when(mPadAdjusterGenerator.apply(any())).thenReturn(mPadAdjuster);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        var lifecycleCallbacks = mDelegate.getEdgeToEdgeLifecycleCallbacksForTesting();
        assertNotNull(lifecycleCallbacks);

        Fragment mockFragment = mock(Fragment.class);
        when(mMockSettingsHostFragment.containsFragment(mockFragment)).thenReturn(true);
        FrameLayout view = new FrameLayout(mActivity);
        RecyclerView recyclerView = new RecyclerView(mActivity);
        view.addView(recyclerView);

        lifecycleCallbacks.onFragmentViewCreated(mFragmentManager, mockFragment, view, null);

        verify(mPadAdjusterGenerator).apply(recyclerView);
        assertEquals(1, mDelegate.getEdgeToEdgePadAdjustersForTesting().size());
        assertEquals(
                mPadAdjuster, mDelegate.getEdgeToEdgePadAdjustersForTesting().get(mockFragment));

        lifecycleCallbacks.onFragmentViewDestroyed(mFragmentManager, mockFragment);

        verify(mPadAdjuster).destroy();
        assertTrue(mDelegate.getEdgeToEdgePadAdjustersForTesting().isEmpty());
    }

    @Test
    public void testEdgeToEdge_destroyedOnDestroySettings() {
        when(mPadAdjusterGenerator.apply(any())).thenReturn(mPadAdjuster);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        var lifecycleCallbacks = mDelegate.getEdgeToEdgeLifecycleCallbacksForTesting();
        assertNotNull(lifecycleCallbacks);

        Fragment mockFragment = mock(Fragment.class);
        when(mMockSettingsHostFragment.containsFragment(mockFragment)).thenReturn(true);
        FrameLayout view = new FrameLayout(mActivity);
        RecyclerView recyclerView = new RecyclerView(mActivity);
        view.addView(recyclerView);

        lifecycleCallbacks.onFragmentViewCreated(mFragmentManager, mockFragment, view, null);

        mDelegate.destroySettings();

        verify(mPadAdjuster).destroy();
        assertTrue(mDelegate.getEdgeToEdgePadAdjustersForTesting().isEmpty());
        assertNull(mDelegate.getEdgeToEdgeLifecycleCallbacksForTesting());
    }

    @Test
    public void testEdgeToEdge_ignoredForNonSettingsFragmentsOrWithoutRecyclerView() {
        when(mPadAdjusterGenerator.apply(any())).thenReturn(mPadAdjuster);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        var lifecycleCallbacks = mDelegate.getEdgeToEdgeLifecycleCallbacksForTesting();
        assertNotNull(lifecycleCallbacks);

        // 1. MultiColumnSettings should be ignored.
        FrameLayout view1 = new FrameLayout(mActivity);
        view1.addView(new RecyclerView(mActivity));
        lifecycleCallbacks.onFragmentViewCreated(
                mFragmentManager, mMultiColumnSettings, view1, null);
        verify(mPadAdjusterGenerator, never()).apply(any());

        // 2. Fragment not hosted by mMockSettingsHostFragment should be ignored.
        Fragment otherFragment = mock(Fragment.class);
        when(mMockSettingsHostFragment.containsFragment(otherFragment)).thenReturn(false);
        FrameLayout view2 = new FrameLayout(mActivity);
        view2.addView(new RecyclerView(mActivity));
        lifecycleCallbacks.onFragmentViewCreated(mFragmentManager, otherFragment, view2, null);
        verify(mPadAdjusterGenerator, never()).apply(any());

        // 3. Settings fragment with no recycler_view should be ignored.
        Fragment mockFragmentWithoutRecycler = mock(Fragment.class);
        when(mMockSettingsHostFragment.containsFragment(mockFragmentWithoutRecycler))
                .thenReturn(true);
        FrameLayout view3 = new FrameLayout(mActivity);
        view3.addView(new View(mActivity));
        lifecycleCallbacks.onFragmentViewCreated(
                mFragmentManager, mockFragmentWithoutRecycler, view3, null);
        verify(mPadAdjusterGenerator, never()).apply(any());
        assertTrue(mDelegate.getEdgeToEdgePadAdjustersForTesting().isEmpty());
    }

    @Test
    public void testEdgeToEdge_attachesAdjustersRecursivelyToExistingChildFragments() {
        FragmentManager mockChildFragmentManager = mock(FragmentManager.class);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getHostFragmentManager())
                .thenReturn(mockChildFragmentManager);

        Fragment childFragment = mock(Fragment.class);
        when(mMockSettingsHostFragment.containsFragment(childFragment)).thenReturn(true);
        FrameLayout childView = new FrameLayout(mActivity);
        RecyclerView childRecyclerView = new RecyclerView(mActivity);
        childView.addView(childRecyclerView);
        when(childFragment.getView()).thenReturn(childView);

        List<Fragment> childFragments = new ArrayList<>();
        childFragments.add(childFragment);
        when(mockChildFragmentManager.getFragments()).thenReturn(childFragments);

        when(mPadAdjusterGenerator.apply(any())).thenReturn(mPadAdjuster);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        verify(mPadAdjusterGenerator, atLeastOnce()).apply(childRecyclerView);
        assertEquals(1, mDelegate.getEdgeToEdgePadAdjustersForTesting().size());
        assertEquals(
                mPadAdjuster, mDelegate.getEdgeToEdgePadAdjustersForTesting().get(childFragment));
    }

    @Test
    public void testFindRecyclerView() {
        assertNull(SettingsPageFragmentDelegateImpl.findRecyclerView(new View(mActivity)));

        RecyclerView recyclerView = new RecyclerView(mActivity);
        assertEquals(recyclerView, SettingsPageFragmentDelegateImpl.findRecyclerView(recyclerView));

        FrameLayout root = new FrameLayout(mActivity);
        LinearLayout inner = new LinearLayout(mActivity);
        root.addView(new View(mActivity));
        root.addView(inner);
        inner.addView(recyclerView);
        assertEquals(recyclerView, SettingsPageFragmentDelegateImpl.findRecyclerView(root));
    }

    private void verifyBackStackListenersRemovedOnDestroy(
            FragmentManager hostChildFragmentManager,
            FragmentManager multiColumnChildFragmentManager) {
        ArgumentCaptor<FragmentManager.OnBackStackChangedListener> hostListenerCaptor =
                ArgumentCaptor.forClass(FragmentManager.OnBackStackChangedListener.class);
        verify(hostChildFragmentManager)
                .addOnBackStackChangedListener(hostListenerCaptor.capture());

        ArgumentCaptor<FragmentManager.OnBackStackChangedListener> multiColumnListenerCaptor =
                ArgumentCaptor.forClass(FragmentManager.OnBackStackChangedListener.class);
        verify(multiColumnChildFragmentManager)
                .addOnBackStackChangedListener(multiColumnListenerCaptor.capture());

        FragmentManager.OnBackStackChangedListener listener = hostListenerCaptor.getValue();
        assertNotNull(listener);
        assertSame(listener, multiColumnListenerCaptor.getValue());

        mDelegate.destroySettings();

        verify(hostChildFragmentManager).removeOnBackStackChangedListener(listener);
        verify(multiColumnChildFragmentManager).removeOnBackStackChangedListener(listener);
    }

    @Test
    public void testDestroySettings_removesBackStackChangedListeners_deferredPath() {
        FragmentManager hostChildFragmentManager = mock(FragmentManager.class);
        FragmentManager multiColumnChildFragmentManager = mock(FragmentManager.class);
        when(mMockSettingsHostFragment.getHostFragmentManager())
                .thenReturn(hostChildFragmentManager);
        when(mMultiColumnSettings.getChildFragmentManagerOrNull())
                .thenReturn(multiColumnChildFragmentManager);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        triggerFragmentViewCreated();

        verifyBackStackListenersRemovedOnDestroy(
                hostChildFragmentManager, multiColumnChildFragmentManager);
    }

    @Test
    public void testDestroySettings_removesBackStackChangedListeners_warmPath() {
        FragmentManager hostChildFragmentManager = mock(FragmentManager.class);
        FragmentManager multiColumnChildFragmentManager = mock(FragmentManager.class);
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getHostFragmentManager())
                .thenReturn(hostChildFragmentManager);
        when(mMultiColumnSettings.getView()).thenReturn(mFragmentView);
        when(mMultiColumnSettings.getChildFragmentManagerOrNull())
                .thenReturn(multiColumnChildFragmentManager);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);

        verifyBackStackListenersRemovedOnDestroy(
                hostChildFragmentManager, multiColumnChildFragmentManager);
    }

    @Test
    public void testDestroySettings_nullChildFragmentManagers_safeCleanup() {
        when(mMockSettingsHostFragment.isAttachedToActivity()).thenReturn(true);
        when(mMockSettingsHostFragment.getHostFragmentManager()).thenReturn(null);
        when(mMultiColumnSettings.getView()).thenReturn(mFragmentView);
        when(mMultiColumnSettings.getChildFragmentManagerOrNull()).thenReturn(null);

        mDelegate.initSettings(mContainerView, "", mPadAdjusterGenerator);
        mDelegate.destroySettings();

        verify(mMockSettingsHostFragment, atLeastOnce()).getHostFragmentManager();
        verify(mMultiColumnSettings).getChildFragmentManagerOrNull();
    }
}
