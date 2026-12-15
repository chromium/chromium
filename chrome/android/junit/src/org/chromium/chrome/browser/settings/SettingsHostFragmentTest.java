// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.content.res.Resources.Theme;
import android.net.Uri;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.View;

import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentManager;
import androidx.lifecycle.Lifecycle;
import androidx.preference.Preference;
import androidx.preference.PreferenceFragmentCompat;
import androidx.preference.PreferenceScreen;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.core.app.ActivityScenario;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.DeviceInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.toolbar.adaptive.settings.AdaptiveToolbarSettingsFragment;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.settings.PaddedItemDecorationWithDivider;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.site_settings.BaseSiteSettingsFragment;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.sync.SyncService;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.function.Supplier;

/** Unit tests for {@link SettingsHostFragment}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(qualifiers = "w720dp-h1024dp")
@EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB)
public class SettingsHostFragmentTest {
    @Rule
    public ActivityScenarioRule<TestChromeBaseAppCompatActivity> mActivityScenarios =
            new ActivityScenarioRule<>(TestChromeBaseAppCompatActivity.class);

    private TestChromeBaseAppCompatActivity mActivity;
    private Profile mProfile;
    private SettingsHostFragment mSettingsHostFragment;

    /** Subclass SettingsHostFragment to mock initial fragment instantiation. */
    public static class TestSettingsHostFragment extends SettingsHostFragment {
        private @Nullable Intent mCapturedIntent;

        @Override
        protected Fragment createInitialFragment(@Nullable Intent intent) {
            mCapturedIntent = intent;
            return new FirstFakeSettingsFragment();
        }

        public @Nullable Intent getCapturedIntent() {
            return mCapturedIntent;
        }
    }

    @Before
    public void setUp() {
        mActivityScenarios
                .getScenario()
                .onActivity(
                        activity -> {
                            mActivity = activity;
                            ApplicationStatus.onStateChangeForTesting(
                                    activity, ActivityState.RESUMED);
                        });
        mProfile = mock(Profile.class);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        IdentityServicesProvider.setSigninManagerForTesting(mock(SigninManager.class));
        TemplateUrlServiceFactory.setInstanceForTesting(mock(TemplateUrlService.class));
        SyncServiceFactory.setInstanceForTesting(mock(SyncService.class));
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
    }

    private void attachHostFragment() {
        mSettingsHostFragment = new TestSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();
    }

    @Test
    @Config(qualifiers = "sw320dp")
    public void testConstructor_NarrowScreen_Succeeds() {
        // The framework re-instantiates this fragment when the activity is recreated, which can
        // happen after a screen width change that makes SettingsInTab.shouldOpenSettingsInTab()
        // return false. Construction must keep working so the open settings tab survives. See
        // crbug.com/562619494.
        assertFalse(SettingsInTab.shouldOpenSettingsInTab());
        SettingsHostFragment fragment = new SettingsHostFragment();
        assertTrue(fragment.isShownInTab());
    }

    @Test
    public void testIsShownInTab() {
        attachHostFragment();
        assertTrue(mSettingsHostFragment.isShownInTab());
        assertTrue(SettingsHostUtil.isShownInTab(mSettingsHostFragment));
    }

    @Test
    public void testInitialFragmentAttached() {
        attachHostFragment();
        Fragment current =
                mSettingsHostFragment
                        .getChildFragmentManager()
                        .findFragmentById(mSettingsHostFragment.getView().getId());
        assertNotNull("Initial fragment should be attached", current);
        assertTrue(
                "Initial fragment should be FirstFakeSettingsFragment",
                current instanceof FirstFakeSettingsFragment);
    }

    @Test
    public void testContextProvidesTheme() {
        attachHostFragment();
        Context context = mSettingsHostFragment.getContext();
        assertNotNull(context);
        assertEquals(R.style.ThemeOverlay_Chromium_Settings, context.getThemeResId());
    }

    @Test
    public void testContextPreservesThemeAttributes() {
        // Record the default attribute value on the activity theme.
        TypedValue defaultTv = new TypedValue();
        mActivity.getTheme().resolveAttribute(android.R.attr.colorAccent, defaultTv, true);

        // Apply a theme overlay to the activity and verify the attribute changes.
        mActivity.getTheme().applyStyle(R.style.ThemeOverlay_Chromium_Settings_Containment, true);
        TypedValue customTv = new TypedValue();
        mActivity.getTheme().resolveAttribute(android.R.attr.colorAccent, customTv, true);
        assertNotEquals(defaultTv.data, customTv.data);

        // Verify that SettingsHostFragment's themed context preserves the overlaid attribute.
        attachHostFragment();
        Context context = mSettingsHostFragment.getContext();
        assertNotNull(context);

        Theme theme = context.getTheme();
        TypedValue contextTv = new TypedValue();
        assertTrue(theme.resolveAttribute(android.R.attr.colorAccent, contextTv, true));
        assertEquals(customTv.data, contextTv.data);
    }

    @Test
    public void testOnPreferenceStartFragment() {
        attachHostFragment();
        Preference preference = mock(Preference.class);
        when(preference.getFragment()).thenReturn(SecondFakeSettingsFragment.class.getName());
        Bundle extras = new Bundle();
        extras.putString("test_key", "test_value");
        when(preference.getExtras()).thenReturn(extras);

        PreferenceFragmentCompat caller = mock(PreferenceFragmentCompat.class);
        boolean handled = mSettingsHostFragment.onPreferenceStartFragment(caller, preference);

        assertTrue("Preference start fragment should be handled", handled);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();

        Fragment current =
                mSettingsHostFragment
                        .getChildFragmentManager()
                        .findFragmentById(mSettingsHostFragment.getView().getId());
        assertNotNull("New fragment should be attached", current);
        assertTrue(
                "New fragment should be SecondFakeSettingsFragment",
                current instanceof SecondFakeSettingsFragment);
        assertEquals("test_value", current.getArguments().getString("test_key"));
        assertEquals(1, mSettingsHostFragment.getChildFragmentManager().getBackStackEntryCount());
    }

    @Test
    public void testCreateInitialFragment() {
        SettingsHostFragment fragment = new SettingsHostFragment();

        Fragment initial = fragment.createInitialFragment(null);
        assertTrue(
                "Initial fragment should be MultiColumnSettings",
                initial instanceof MultiColumnSettings);
    }

    @Test
    public void testOnViewCreated_usesLastIntentIfPresent() {
        Intent lastIntent = new Intent();
        lastIntent.putExtra("test_extra", "value");
        SettingsIntentUtil.setLastIntentForTesting(lastIntent);

        var fragment = new TestSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(android.R.id.content, fragment, SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        assertSame(lastIntent, fragment.getCapturedIntent());
        // The intent is consumed, so a settings tab opened later won't reuse it.
        assertNull(SettingsIntentUtil.takeLastIntent());
    }

    @Test
    public void testOnViewCreated_noLastIntent_ignoresUntrustedActivityIntent() {
        SettingsIntentUtil.setLastIntentForTesting(null);
        // The host activity is exported, so another app can supply extras on its intent. Without
        // trusted Chrome extras, the activity intent must be ignored. https://crbug.com/592298349
        mActivity
                .getIntent()
                .putExtra(
                        SettingsIntentUtil.EXTRA_SHOW_FRAGMENT,
                        SecondFakeSettingsFragment.class.getName());

        var fragment = new TestSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(android.R.id.content, fragment, SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        assertNull(fragment.getCapturedIntent());
    }

    @Test
    public void testOnViewCreated_noLastIntent_ignoresTrustedNonSettingsActivityIntent() {
        SettingsIntentUtil.setLastIntentForTesting(null);
        Intent nonSettingsIntent = new Intent(mActivity, TestChromeBaseAppCompatActivity.class);
        nonSettingsIntent.setData(Uri.parse("https://example.com"));
        nonSettingsIntent.putExtra(
                SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, SecondFakeSettingsFragment.class.getName());
        IntentUtils.addTrustedIntentExtras(nonSettingsIntent);

        try (ActivityScenario<TestChromeBaseAppCompatActivity> scenario =
                ActivityScenario.launch(nonSettingsIntent)) {
            scenario.onActivity(
                    activity -> {
                        var fragment = new TestSettingsHostFragment();
                        activity.getSupportFragmentManager()
                                .beginTransaction()
                                .add(
                                        android.R.id.content,
                                        fragment,
                                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                                .commitNow();
                        assertNull(fragment.getCapturedIntent());
                    });
        }
    }

    @Test
    public void testOnViewCreated_noLastIntent_fallsBackToTrustedSettingsActivityIntent() {
        SettingsIntentUtil.setLastIntentForTesting(null);
        Intent settingsIntent = new Intent(mActivity, TestChromeBaseAppCompatActivity.class);
        settingsIntent.setData(Uri.parse(UrlConstants.SETTINGS_URL));
        settingsIntent.putExtra(
                SettingsIntentUtil.EXTRA_SHOW_FRAGMENT, SecondFakeSettingsFragment.class.getName());
        IntentUtils.addTrustedIntentExtras(settingsIntent);

        try (ActivityScenario<TestChromeBaseAppCompatActivity> scenario =
                ActivityScenario.launch(settingsIntent)) {
            scenario.onActivity(
                    activity -> {
                        var fragment = new TestSettingsHostFragment();
                        activity.getSupportFragmentManager()
                                .beginTransaction()
                                .add(
                                        android.R.id.content,
                                        fragment,
                                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                                .commitNow();
                        assertSame(activity.getIntent(), fragment.getCapturedIntent());
                    });
        }
    }

    @Test
    public void testClearInitialUrl() {
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        mSettingsHostFragment.setInitialUrl("chrome://settings/appearance");
        multiColumnSettings.setInitialUrl("chrome://settings/appearance");
        assertEquals("chrome://settings/appearance", mSettingsHostFragment.getInitialUrl());
        assertEquals("chrome://settings/appearance", multiColumnSettings.getInitialUrl());

        mSettingsHostFragment.clearInitialUrl();
        assertNull(
                "clearInitialUrl should clear initial URL on SettingsHostFragment",
                mSettingsHostFragment.getInitialUrl());
        assertNull(
                "clearInitialUrl should clear initial URL on child MultiColumnSettings",
                multiColumnSettings.getInitialUrl());
    }

    @Test
    public void testGetAndShowFragment() {
        attachHostFragment();
        assertEquals(mSettingsHostFragment, SettingsHostFragment.get(mActivity));

        boolean shown =
                mSettingsHostFragment.showFragment(
                        new SecondFakeSettingsFragment(),
                        /* addToBackStack= */ true,
                        /* tag= */ null);
        assertTrue("showFragment should succeed when attached", shown);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();

        Fragment current = mSettingsHostFragment.getActiveFragment();
        assertNotNull("Active fragment should be present", current);
        assertTrue(
                "Active fragment should be SecondFakeSettingsFragment",
                current instanceof SecondFakeSettingsFragment);
    }

    @Test
    public void testShowFragment_NullFragment_ShowsInitialFragment() {
        attachHostFragment();
        // First show some other fragment.
        mSettingsHostFragment.showFragment(
                new SecondFakeSettingsFragment(), /* addToBackStack= */ false, /* tag= */ null);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();
        assertTrue(mSettingsHostFragment.getActiveFragment() instanceof SecondFakeSettingsFragment);

        // Now show null fragment, which should show initial fragment (FakeSettingsFragment).
        boolean shown =
                mSettingsHostFragment.showFragment(
                        null, /* addToBackStack= */ false, /* tag= */ null);
        assertTrue("showFragment should succeed for null fragment", shown);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();

        Fragment current = mSettingsHostFragment.getActiveFragment();
        assertNotNull("Active fragment should be present", current);
        assertTrue(
                "Active fragment should be FirstFakeSettingsFragment after passing null",
                current instanceof FirstFakeSettingsFragment);
    }

    @Test
    public void testShowFragment_NullFragment_ResetsDetailFragment() {
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        // First show a detail fragment with addToBackStack=true.
        multiColumnSettings.showDetailFragment(
                new SecondFakeSettingsFragment(), /* addToBackStack= */ true, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        assertEquals(1, multiColumnSettings.getChildFragmentManager().getBackStackEntryCount());

        // Now show null fragment, which should reset the detail fragment and clear back stack.
        boolean shown =
                mSettingsHostFragment.showFragment(
                        null, /* addToBackStack= */ false, /* tag= */ null);
        assertTrue("showFragment should succeed for null fragment", shown);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();

        assertEquals(0, multiColumnSettings.getChildFragmentManager().getBackStackEntryCount());
    }

    /**
     * Regression test for crbug.com/571768954: showing a detail fragment while the activity's
     * FragmentManager has already saved its state (e.g. during post-native tab restoration while
     * the activity is stopped) must defer the transaction until onResume() instead of crashing in
     * FragmentManager.checkStateLoss().
     */
    @Test
    public void testShowFragment_WhenStateSaved_DefersUntilResume() {
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        mActivityScenarios.getScenario().moveToState(Lifecycle.State.CREATED);
        assertTrue(multiColumnSettings.getChildFragmentManager().isStateSaved());

        Bundle args = new Bundle();
        args.putString("test_key", "test_value");
        SecondFakeSettingsFragment fragment = new SecondFakeSettingsFragment();
        fragment.setArguments(args);
        boolean shown =
                mSettingsHostFragment.showFragment(
                        fragment, /* addToBackStack= */ true, /* tag= */ "test_tag");
        assertTrue("showFragment should succeed when state is saved", shown);
        assertEquals(
                "Transaction should be deferred while state is saved",
                0,
                multiColumnSettings.getChildFragmentManager().getBackStackEntryCount());

        mActivityScenarios.getScenario().moveToState(Lifecycle.State.RESUMED);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();

        Fragment detail =
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail);
        assertTrue(
                "Deferred detail fragment should be shown after resuming",
                detail instanceof SecondFakeSettingsFragment);
        assertEquals("test_value", detail.getArguments().getString("test_key"));
        assertEquals(1, multiColumnSettings.getChildFragmentManager().getBackStackEntryCount());
        assertEquals(
                "test_tag",
                multiColumnSettings.getChildFragmentManager().getBackStackEntryAt(0).getName());
    }

    @Test
    @Config(qualifiers = "w320dp")
    public void testShowFragment_NullFragment_SingleColumn_RemovesDetailFragment() {
        DeviceInfo.setIsDesktopForTesting(true);
        mSettingsHostFragment = new TestSingleColumnMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        // Show a detail fragment.
        multiColumnSettings.showDetailFragment(
                new SecondFakeSettingsFragment(), /* addToBackStack= */ false, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        assertNotNull(
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail));

        // Now show null fragment, which in single-column mode should remove the detail fragment.
        boolean shown =
                mSettingsHostFragment.showFragment(
                        null, /* addToBackStack= */ false, /* tag= */ null);
        assertTrue("showFragment should succeed for null fragment", shown);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();

        assertNull(
                "Detail fragment should be removed in single column mode",
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail));
    }

    /**
     * Regression test for the root settings counterpart of crbug.com/571768954: showing main
     * settings in single-column mode pops the detail back stack, which FragmentManager refuses
     * while its state is saved (e.g. during post-native tab restoration while the activity is
     * stopped). The request must be deferred until onResume() instead of crashing in
     * FragmentManager.checkStateLoss(), and must supersede a detail page deferred before it.
     */
    @Test
    @Config(qualifiers = "w320dp")
    public void testShowFragment_NullFragment_SingleColumn_WhenStateSaved_DefersUntilResume() {
        DeviceInfo.setIsDesktopForTesting(true);
        mSettingsHostFragment = new TestSingleColumnMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);
        FragmentManager fragmentManager = multiColumnSettings.getChildFragmentManager();

        // Open a detail page on the back stack, as a page opened from search is.
        multiColumnSettings.showDetailFragment(
                new SecondFakeSettingsFragment(), /* addToBackStack= */ true, /* tag= */ null);
        fragmentManager.executePendingTransactions();
        assertEquals(1, fragmentManager.getBackStackEntryCount());

        mActivityScenarios.getScenario().moveToState(Lifecycle.State.CREATED);
        assertTrue(fragmentManager.isStateSaved());

        // A detail page requested while state is saved is deferred until onResume(). A later
        // request for main settings must win over it.
        multiColumnSettings.showDetailFragment(
                new FirstFakeSettingsFragment(), /* addToBackStack= */ false, /* tag= */ null);
        boolean shown =
                mSettingsHostFragment.showFragment(
                        null, /* addToBackStack= */ false, /* tag= */ null);
        assertTrue("showFragment should succeed when state is saved", shown);
        assertEquals(
                "Back stack should be left alone while state is saved",
                1,
                fragmentManager.getBackStackEntryCount());

        mActivityScenarios.getScenario().moveToState(Lifecycle.State.RESUMED);
        fragmentManager.executePendingTransactions();
        ShadowLooper.idleMainLooper();
        fragmentManager.executePendingTransactions();

        assertEquals(
                "Back stack should be cleared after resuming",
                0,
                fragmentManager.getBackStackEntryCount());
        assertNull(
                "Detail fragment should be removed when returning to root settings",
                fragmentManager.findFragmentById(R.id.preferences_detail));
    }

    @Test
    @Config(qualifiers = "w320dp")
    public void testIsTwoColumn_UnlaidOutFallback_NarrowDisplay() {
        DeviceInfo.setIsDesktopForTesting(true);
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);
        assertFalse(
                "isTwoColumn should return false on narrow display before layout pass",
                multiColumnSettings.isTwoColumn());
    }

    @Test
    @Config(qualifiers = "w1024dp")
    public void testIsTwoColumn_UnlaidOutFallback_WideDisplay() {
        DeviceInfo.setIsDesktopForTesting(true);
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);
        assertTrue(
                "isTwoColumn should return true on wide display before layout pass",
                multiColumnSettings.isTwoColumn());
    }

    @Test
    public void testShowFragment_MainSettingsFragment_ResetsDetailFragment() {
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        // First show a detail fragment with addToBackStack=true.
        multiColumnSettings.showDetailFragment(
                new SecondFakeSettingsFragment(), /* addToBackStack= */ true, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        assertEquals(1, multiColumnSettings.getChildFragmentManager().getBackStackEntryCount());

        // Now show MainSettings fragment, which should reset the detail fragment and clear back
        // stack.
        boolean shown =
                mSettingsHostFragment.showFragment(
                        new TestMainSettings(), /* addToBackStack= */ false, /* tag= */ null);
        assertTrue("showFragment should succeed for MainSettings fragment", shown);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();

        assertEquals(0, multiColumnSettings.getChildFragmentManager().getBackStackEntryCount());
    }

    /**
     * A page opened from outside settings by an id that implies no arguments is shown from the
     * Intent that names it. It is created with an empty Bundle rather than none, as it is when
     * opened from a preference or a Url, so that the page can read its arguments without a null
     * check.
     */
    @Test
    @Config(qualifiers = "w320dp")
    public void testStartSettingsById_WithoutArgs_PageShownFromIntentHasArguments() {
        DeviceInfo.setIsDesktopForTesting(true);
        SettingsIntentUtil.setLastIntentForTesting(null);

        new SettingsNavigationImpl()
                .startSettings(mActivity, SettingsNavigation.SettingsFragment.ADAPTIVE_TOOLBAR);
        Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(
                AdaptiveToolbarSettingsFragment.class.getName(),
                intent.getStringExtra(SettingsIntentUtil.EXTRA_SHOW_FRAGMENT));

        mSettingsHostFragment = new TestSingleColumnMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();
        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);
        multiColumnSettings.setPendingFragmentIntent(intent);

        Fragment page = multiColumnSettings.onCreateInitialDetailFragment();
        assertTrue(page instanceof AdaptiveToolbarSettingsFragment);
        assertNotNull(page.getArguments());
        assertTrue(page.getArguments().isEmpty());
    }

    /** Subclass SettingsHostFragment to mock initial fragment instantiation. */
    public static class TestMultiColumnSettingsHostFragment extends SettingsHostFragment {
        @Override
        protected Fragment createInitialFragment(@Nullable Intent intent) {
            return new TestMultiColumnSettings();
        }
    }

    /** Subclass SettingsHostFragment for single column mode with null initial detail. */
    public static class TestSingleColumnMultiColumnSettingsHostFragment
            extends SettingsHostFragment {
        @Override
        protected Fragment createInitialFragment(@Nullable Intent intent) {
            return new TestSingleColumnMultiColumnSettings();
        }
    }

    @Test
    public void testFinishCurrentSettings() {
        attachHostFragment();
        mSettingsHostFragment.showFragment(
                new SecondFakeSettingsFragment(), /* addToBackStack= */ false, /* tag= */ null);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();
        Fragment active = mSettingsHostFragment.getActiveFragment();
        assertTrue(active instanceof SecondFakeSettingsFragment);

        // Finishing settings returns to the main settings UI.
        mSettingsHostFragment.finishCurrentSettings(active);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();
        assertTrue(mSettingsHostFragment.getActiveFragment() instanceof FirstFakeSettingsFragment);
    }

    @Test
    public void testFinishCurrentSettings_MultiColumnSettings_TwoColumnMode() {
        // Create a MultiColumnSettings with a FirstFakeSettingsFragment as the initial fragment.
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        // Show a detail fragment in two-column mode.
        multiColumnSettings.showDetailFragment(
                new SecondFakeSettingsFragment(), /* addToBackStack= */ false, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();

        Fragment active = mSettingsHostFragment.getMainFragment();
        assertTrue(active instanceof SecondFakeSettingsFragment);

        // Finishing settings should reset the detail fragment to the initial detail fragment.
        mSettingsHostFragment.finishCurrentSettings(active);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        assertTrue(mSettingsHostFragment.getMainFragment() instanceof FirstFakeSettingsFragment);
    }

    /**
     * Tests that finishing a detail settings fragment in single-column mode closes the sliding pane
     * and removes the detail fragment, returning to the MainSettings page.
     */
    @Test
    @Config(qualifiers = "w320dp")
    public void testFinishCurrentSettings_MultiColumnSettings_SingleColumnMode() {
        DeviceInfo.setIsDesktopForTesting(true);
        mSettingsHostFragment = new TestSingleColumnMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        SecondFakeSettingsFragment detailFragment = new SecondFakeSettingsFragment();
        multiColumnSettings.showDetailFragment(
                detailFragment, /* addToBackStack= */ false, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        assertNotNull(
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail));

        mSettingsHostFragment.finishCurrentSettings(detailFragment);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();

        assertNull(
                "Detail fragment should be removed in single column mode",
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail));
    }

    /**
     * Tests that popping a child detail settings fragment in single-column mode retains the base
     * detail fragment in the detail pane rather than removing it and closing the sliding pane.
     */
    @Test
    @Config(qualifiers = "w320dp")
    public void testPopBackStack_MultiColumnSettings_SingleColumnMode_RetainsBaseDetailFragment() {
        DeviceInfo.setIsDesktopForTesting(true);
        mSettingsHostFragment = new TestSingleColumnMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        SecondFakeSettingsFragment baseDetailFragment = new SecondFakeSettingsFragment();
        multiColumnSettings.showDetailFragment(
                baseDetailFragment, /* addToBackStack= */ false, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        assertEquals(
                baseDetailFragment,
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail));

        // Open child subpage with addToBackStack = true (e.g. going from Safety Check to Safe
        // Browsing).
        FirstFakeSettingsFragment childDetailFragment = new FirstFakeSettingsFragment();
        multiColumnSettings.showDetailFragment(
                childDetailFragment, /* addToBackStack= */ true, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        assertEquals(
                childDetailFragment,
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail));

        // Pop the back stack (e.g. user navigated back from child detail fragment).
        multiColumnSettings.popBackStack();
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        ShadowLooper.idleMainLooper();

        assertEquals(
                "Base detail fragment should be retained when popping child detail fragment",
                baseDetailFragment,
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail));
        assertTrue(
                "Sliding pane should remain open after popping child detail fragment",
                multiColumnSettings.getSlidingPaneLayout().isOpen());

        // Finish base detail fragment to return to root settings.
        mSettingsHostFragment.finishCurrentSettings(baseDetailFragment);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();
        ShadowLooper.idleMainLooper();

        assertNull(
                "Detail fragment should be removed when returning to root",
                multiColumnSettings
                        .getChildFragmentManager()
                        .findFragmentById(R.id.preferences_detail));
    }

    /**
     * Tests that SettingsHostFragment.get(Fragment) correctly resolves the host fragment from any
     * child fragment within the settings hierarchy.
     */
    @Test
    public void testGet_FromFragment() {
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        SecondFakeSettingsFragment detailFragment = new SecondFakeSettingsFragment();
        multiColumnSettings.showDetailFragment(
                detailFragment, /* addToBackStack= */ false, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();

        assertEquals(mSettingsHostFragment, SettingsHostFragment.get(detailFragment));
        assertEquals(mSettingsHostFragment, SettingsHostFragment.get(multiColumnSettings));
        assertNull(SettingsHostFragment.get(new SecondFakeSettingsFragment()));
        assertNull(SettingsHostFragment.get((Fragment) null));
    }

    /**
     * Tests that SettingsHostFragment.containsFragment(Fragment) returns true for fragments hosted
     * by this SettingsHostFragment and false otherwise.
     */
    @Test
    public void testContainsFragment() {
        mSettingsHostFragment = new TestMultiColumnSettingsHostFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(
                        android.R.id.content,
                        mSettingsHostFragment,
                        SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        MultiColumnSettings multiColumnSettings =
                (MultiColumnSettings) mSettingsHostFragment.getActiveFragment();
        assertNotNull(multiColumnSettings);

        SecondFakeSettingsFragment detailFragment = new SecondFakeSettingsFragment();
        multiColumnSettings.showDetailFragment(
                detailFragment, /* addToBackStack= */ false, /* tag= */ null);
        multiColumnSettings.getChildFragmentManager().executePendingTransactions();

        assertTrue(mSettingsHostFragment.containsFragment(detailFragment));
        assertTrue(mSettingsHostFragment.containsFragment(multiColumnSettings));
        assertFalse(mSettingsHostFragment.containsFragment(new SecondFakeSettingsFragment()));
        assertFalse(mSettingsHostFragment.containsFragment(null));
    }

    @Test
    public void testSetDependencyProvider_whenNotAdded_defersRegistrationUntilAttached() {
        SettingsHostFragment fragment = new TestSettingsHostFragment();
        FragmentDependencyProvider mockProvider = mock(FragmentDependencyProvider.class);

        // setDependencyProvider should not throw when fragment is unattached
        fragment.setDependencyProvider(mockProvider);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(android.R.id.content, fragment, SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        assertNotNull(fragment.getChildFragmentManager());
    }

    @Test
    public void testOnAttach_registersWideDisplayPaddingApplier() {
        attachHostFragment();
        TestPreferenceFragment fragment = new TestPreferenceFragment();
        mSettingsHostFragment.showFragment(fragment, /* addToBackStack= */ false, /* tag= */ null);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();

        View view = fragment.getView();
        assertNotNull(view);
        RecyclerView recyclerView = view.findViewById(R.id.recycler_view);
        assertNotNull(recyclerView);

        // Trigger global layout to execute WideDisplayPadding.apply()
        view.getViewTreeObserver().dispatchOnGlobalLayout();

        // WideDisplayPadding.apply should have added PaddedItemDecorationWithDivider
        boolean hasPaddedDecoration = false;
        for (int i = 0; i < recyclerView.getItemDecorationCount(); i++) {
            if (recyclerView.getItemDecorationAt(i) instanceof PaddedItemDecorationWithDivider) {
                hasPaddedDecoration = true;
                break;
            }
        }
        assertTrue(
                "WideDisplayPadding should add PaddedItemDecorationWithDivider",
                hasPaddedDecoration);
    }

    @Test
    public void testSetDependencyProvider_appliesDependenciesToExistingChildFragments() {
        // A host attached before native is initialized cannot make a pending provider in
        // onAttach(), so its children get dependencies when the real provider arrives.
        ProfileManager.resetForTesting();
        attachHostFragment();
        assertNull(mSettingsHostFragment.getDependencyProviderForTesting());
        TestMainSettings mainSettings = new TestMainSettings();
        mSettingsHostFragment.showFragment(
                mainSettings, /* addToBackStack= */ false, /* tag= */ null);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();
        assertEquals(0, mainSettings.getSetDependenciesCount());

        mProfile = mock(Profile.class);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        FragmentDependencyProvider provider =
                spy(
                        createDependencyProvider(
                                new OneshotSupplierImpl<>(),
                                new OneshotSupplierImpl<>(),
                                new OneshotSupplierImpl<>()));
        mSettingsHostFragment.setDependencyProvider(provider);

        verify(provider)
                .attachDependencies(mSettingsHostFragment.getChildFragmentManager(), mainSettings);
        assertSame(provider, mSettingsHostFragment.getDependencyProviderForTesting());
    }

    @Test
    public void testSetDependencyProvider_keepsPendingProviderAndPopulatesIt() {
        // Attaching without a dependency provider makes the host create a pending one, as when
        // the FragmentManager restores the host after an activity recreation. Children added
        // under it, like restored ones, capture its suppliers before the real provider exists.
        attachHostFragment();
        FragmentDependencyProvider pending =
                mSettingsHostFragment.getDependencyProviderForTesting();
        assertNotNull(pending);
        TestMainSettings mainSettings = new TestMainSettings();
        mSettingsHostFragment.showFragment(
                mainSettings, /* addToBackStack= */ false, /* tag= */ null);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();
        assertEquals(1, mainSettings.getSetDependenciesCount());
        Supplier<@Nullable SnackbarManager> captured = mainSettings.getSnackbarManagerSupplier();
        assertNotNull(captured);
        assertNull(captured.get());

        SnackbarManager snackbarManager = mock(SnackbarManager.class);
        mSettingsHostFragment.setDependencyProvider(
                createDependencyProvider(
                        oneshotOf(mock(WindowAndroid.class)),
                        oneshotOf(snackbarManager),
                        oneshotOf(mock(BottomSheetController.class))));

        // The host keeps the pending provider and resolves what the child captured, rather than
        // providing dependencies a second time.
        assertSame(pending, mSettingsHostFragment.getDependencyProviderForTesting());
        assertSame(snackbarManager, captured.get());
        assertEquals(1, mainSettings.getSetDependenciesCount());

        // A later provider, e.g. from a new SettingsPage adopting this host, changes nothing.
        mSettingsHostFragment.setDependencyProvider(
                createDependencyProvider(
                        oneshotOf(mock(WindowAndroid.class)),
                        oneshotOf(mock(SnackbarManager.class)),
                        oneshotOf(mock(BottomSheetController.class))));
        assertSame(pending, mSettingsHostFragment.getDependencyProviderForTesting());
        assertSame(snackbarManager, captured.get());
        assertEquals(1, mainSettings.getSetDependenciesCount());
    }

    @Test
    public void testSetDependencyProvider_populatesPendingProviderWhenRealSuppliersResolve() {
        attachHostFragment();
        TestMainSettings mainSettings = new TestMainSettings();
        mSettingsHostFragment.showFragment(
                mainSettings, /* addToBackStack= */ false, /* tag= */ null);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();
        Supplier<@Nullable SnackbarManager> captured = mainSettings.getSnackbarManagerSupplier();
        assertNotNull(captured);

        OneshotSupplierImpl<SnackbarManager> snackbarManagerSupplier = new OneshotSupplierImpl<>();
        mSettingsHostFragment.setDependencyProvider(
                createDependencyProvider(
                        new OneshotSupplierImpl<>(),
                        snackbarManagerSupplier,
                        new OneshotSupplierImpl<>()));
        assertNull(captured.get());

        SnackbarManager snackbarManager = mock(SnackbarManager.class);
        snackbarManagerSupplier.set(snackbarManager);
        ShadowLooper.idleMainLooper();
        assertSame(snackbarManager, captured.get());
    }

    @Test
    public void testSetDependencyProvider_beforeAttach_createsNoPendingProvider() {
        SettingsHostFragment fragment = new TestSettingsHostFragment();
        FragmentDependencyProvider provider =
                createDependencyProvider(
                        new OneshotSupplierImpl<>(),
                        new OneshotSupplierImpl<>(),
                        new OneshotSupplierImpl<>());
        fragment.setDependencyProvider(provider);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(android.R.id.content, fragment, SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG)
                .commitNow();

        assertSame(provider, fragment.getDependencyProviderForTesting());
    }

    private FragmentDependencyProvider createDependencyProvider(
            OneshotSupplier<WindowAndroid> windowAndroidSupplier,
            OneshotSupplier<SnackbarManager> snackbarManagerSupplier,
            OneshotSupplier<BottomSheetController> bottomSheetControllerSupplier) {
        return new FragmentDependencyProvider(
                mActivity,
                /* shownInTab= */ true,
                mProfile,
                windowAndroidSupplier,
                mActivity.getActivityResultTracker(),
                snackbarManagerSupplier,
                bottomSheetControllerSupplier,
                mActivity.getModalDialogManagerSupplier(),
                SupplierUtils.ofNull());
    }

    private static <T> OneshotSupplier<T> oneshotOf(T value) {
        OneshotSupplierImpl<T> supplier = new OneshotSupplierImpl<>();
        supplier.set(value);
        return supplier;
    }

    @Test
    public void testActivityRecreation_themeSwitch_populatesDependenciesOnRestoredFragments() {
        attachHostFragment();
        TestMainSettings mainSettings = new TestMainSettings();
        mSettingsHostFragment.showFragment(
                mainSettings, /* addToBackStack= */ false, /* tag= */ null);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();

        // Simulate activity recreation (e.g. OS theme switch or screen rotation).
        mActivityScenarios.getScenario().recreate();

        mActivityScenarios
                .getScenario()
                .onActivity(
                        activity -> {
                            var manager = activity.getSupportFragmentManager();
                            SettingsHostFragment restoredHost =
                                    (SettingsHostFragment)
                                            manager.findFragmentByTag(
                                                    SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG);
                            assertNotNull("Restored host fragment should exist", restoredHost);

                            Fragment restoredChild = restoredHost.getActiveFragment();
                            assertNotNull("Restored child fragment should exist", restoredChild);
                            assertTrue(
                                    "Restored child fragment should be MainSettings",
                                    restoredChild instanceof MainSettings);

                            MainSettings restoredMain = (MainSettings) restoredChild;
                            assertNotNull("Profile should be set", restoredMain.getProfile());
                            assertNotNull(
                                    "ModalDialogManagerSupplier should be set",
                                    restoredMain.getModalDialogManagerSupplierForTesting());
                            assertNotNull(
                                    "ModalDialogManager should be present",
                                    restoredMain.getModalDialogManagerSupplierForTesting().get());
                        });
    }

    @Test
    public void testActivityRecreation_siteSettings_populatesDependenciesOnRestoredFragments() {
        attachHostFragment();
        TestSiteSettingsFragment siteSettingsFragment = new TestSiteSettingsFragment();
        mSettingsHostFragment.showFragment(
                siteSettingsFragment, /* addToBackStack= */ false, /* tag= */ null);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();

        // Simulate activity recreation (e.g. font size change, OS theme switch).
        mActivityScenarios.getScenario().recreate();

        mActivityScenarios
                .getScenario()
                .onActivity(
                        activity -> {
                            var manager = activity.getSupportFragmentManager();
                            SettingsHostFragment restoredHost =
                                    (SettingsHostFragment)
                                            manager.findFragmentByTag(
                                                    SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG);
                            assertNotNull("Restored host fragment should exist", restoredHost);

                            Fragment restoredChild = restoredHost.getActiveFragment();
                            assertNotNull("Restored child fragment should exist", restoredChild);
                            assertTrue(
                                    "Restored child fragment should be BaseSiteSettingsFragment",
                                    restoredChild instanceof BaseSiteSettingsFragment);

                            BaseSiteSettingsFragment restoredSiteSettings =
                                    (BaseSiteSettingsFragment) restoredChild;
                            assertTrue(
                                    "SiteSettingsDelegate should be set",
                                    restoredSiteSettings.hasSiteSettingsDelegate());
                        });
    }

    @Test
    public void testOnConfigurationChanged_updatesContainment() {
        attachHostFragment();
        SettingsContainmentHelper mockHelper = mock(SettingsContainmentHelper.class);
        mSettingsHostFragment.setContainmentHelperForTesting(mockHelper);

        mSettingsHostFragment.onConfigurationChanged(new Configuration());

        verify(mockHelper).updateContainmentForAttachedFragments(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testSettingsNavigationFactory_createSettingsNavigation() {
        attachHostFragment();
        SettingsNavigation mockNavigation = mock(SettingsNavigation.class);
        mSettingsHostFragment.setSettingsNavigation(mockNavigation);

        SettingsNavigation resolved = SettingsNavigationFactory.createSettingsNavigation(mActivity);
        assertEquals(
                "Should resolve the tab-scoped SettingsNavigation when host is attached and URL nav"
                        + " is enabled",
                mockNavigation,
                resolved);

        SettingsNavigation nullResolved = SettingsNavigationFactory.createSettingsNavigation(null);
        assertNotNull("Should fallback to default instance when context is null", nullResolved);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testSettingsNavigationFactory_createSettingsNavigation_urlNavDisabled() {
        attachHostFragment();
        SettingsNavigation mockNavigation = mock(SettingsNavigation.class);
        mSettingsHostFragment.setSettingsNavigation(mockNavigation);

        SettingsNavigation resolved = SettingsNavigationFactory.createSettingsNavigation(mActivity);
        assertNotNull(resolved);
        assertNotEquals(
                "Should not resolve tab-scoped delegate when URL nav is disabled",
                mockNavigation,
                resolved);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testOnPreferenceStartFragment_DelegatesToSettingsNavigation() {
        attachHostFragment();
        SettingsNavigation mockNavigation = mock(SettingsNavigation.class);
        mSettingsHostFragment.setSettingsNavigation(mockNavigation);

        Preference preference = mock(Preference.class);
        when(preference.getFragment()).thenReturn(SecondFakeSettingsFragment.class.getName());
        Bundle extras = new Bundle();
        extras.putString("test_key", "test_value");
        when(preference.getExtras()).thenReturn(extras);

        PreferenceFragmentCompat caller = mock(PreferenceFragmentCompat.class);
        boolean handled = mSettingsHostFragment.onPreferenceStartFragment(caller, preference);

        assertTrue("Preference start fragment should be handled", handled);
        verify(mockNavigation)
                .startSettings(
                        mSettingsHostFragment.getContext(),
                        SecondFakeSettingsFragment.class,
                        extras);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SETTINGS_IN_TAB_URL_NAV)
    public void testOnPreferenceStartFragment_SearchOpen_UsesFragmentBackStack() {
        attachHostFragment();
        SettingsNavigation mockNavigation = mock(SettingsNavigation.class);
        mSettingsHostFragment.setSettingsNavigation(mockNavigation);
        mSettingsHostFragment.setSearchOpenSupplier(() -> true);

        Preference preference = mock(Preference.class);
        when(preference.getFragment()).thenReturn(SecondFakeSettingsFragment.class.getName());
        when(preference.getExtras()).thenReturn(new Bundle());

        PreferenceFragmentCompat caller = mock(PreferenceFragmentCompat.class);
        boolean handled = mSettingsHostFragment.onPreferenceStartFragment(caller, preference);

        // The page belongs to the search rather than to the tab, so it goes on the back stack
        // search is holding its own pages on, and the tab stays where it is.
        assertTrue("Preference start fragment should be handled", handled);
        verifyNoInteractions(mockNavigation);
        mSettingsHostFragment.getChildFragmentManager().executePendingTransactions();
        assertEquals(1, mSettingsHostFragment.getChildFragmentManager().getBackStackEntryCount());
    }

    @Test
    public void testSaveAndRestoreInstanceState_invokesCallbackAndStoresBundle() {
        attachHostFragment();
        mSettingsHostFragment.setSaveInstanceStateCallback(
                bundle -> bundle.putString("test_key", "test_value"));

        Bundle savedState = new Bundle();
        mSettingsHostFragment.onSaveInstanceState(savedState);
        assertEquals("test_value", savedState.getString("test_key"));

        // Simulate activity recreation with saved state.
        mActivityScenarios.getScenario().recreate();
        mActivityScenarios
                .getScenario()
                .onActivity(
                        activity -> {
                            var manager = activity.getSupportFragmentManager();
                            SettingsHostFragment restoredHost =
                                    (SettingsHostFragment)
                                            manager.findFragmentByTag(
                                                    SettingsHostFragment.SETTINGS_NATIVE_PAGE_TAG);
                            assertNotNull(restoredHost);
                            Bundle restoredState = restoredHost.getSavedInstanceState();
                            assertNotNull(restoredState);
                            assertEquals("test_value", restoredState.getString("test_key"));
                        });
    }

    /** A test PreferenceFragmentCompat subclass. */
    public static class TestPreferenceFragment extends PreferenceFragmentCompat {
        @Override
        public void onCreatePreferences(Bundle savedInstanceState, String rootKey) {
            Context context = getPreferenceManager().getContext();
            PreferenceScreen screen = getPreferenceManager().createPreferenceScreen(context);
            setPreferenceScreen(screen);
        }
    }

    /** Fake settings fragment for testing. */
    public static class FirstFakeSettingsFragment extends Fragment {
        public FirstFakeSettingsFragment() {}
    }

    /** Another fake settings fragment for testing transitions. */
    public static class SecondFakeSettingsFragment extends Fragment {
        public SecondFakeSettingsFragment() {}
    }

    public static class TestHeaderFragment extends PreferenceFragmentCompat {
        public TestHeaderFragment() {}

        @Override
        public void onCreatePreferences(
                @Nullable Bundle savedInstanceState, @Nullable String rootKey) {
            setPreferenceScreen(getPreferenceManager().createPreferenceScreen(requireContext()));
        }
    }

    /** Subclass of MainSettings to inject dependencies and avoid native calls. */
    public static class TestMainSettings extends MainSettings {
        private final Profile mMockProfile = mock(Profile.class);
        private int mSetDependenciesCount;
        private @Nullable Supplier<@Nullable SnackbarManager> mSnackbarManagerSupplier;

        public TestMainSettings() {
            setProfile(mMockProfile);
            setSkipUpdatePreferencesForTesting(true);
        }

        @Override
        public Profile getProfile() {
            return mMockProfile;
        }

        @Override
        public void setDependencies(
                MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
                Supplier<@Nullable WindowAndroid> windowAndroidSupplier,
                ActivityResultTracker activityResultTracker,
                Supplier<@Nullable BottomSheetController> bottomSheetControllerSupplier,
                Supplier<@Nullable SnackbarManager> snackbarManagerSupplier) {
            super.setDependencies(
                    modalDialogManagerSupplier,
                    windowAndroidSupplier,
                    activityResultTracker,
                    bottomSheetControllerSupplier,
                    snackbarManagerSupplier);
            mSetDependenciesCount++;
            mSnackbarManagerSupplier = snackbarManagerSupplier;
        }

        /** Returns how many times the host has provided dependencies to this fragment. */
        public int getSetDependenciesCount() {
            return mSetDependenciesCount;
        }

        /** Returns the snackbar supplier this fragment was given, as it would pass it on. */
        public @Nullable Supplier<@Nullable SnackbarManager> getSnackbarManagerSupplier() {
            return mSnackbarManagerSupplier;
        }

        @Override
        public void onCreatePreferences(
                @Nullable Bundle savedInstanceState, @Nullable String rootKey) {
            setPreferenceScreen(getPreferenceManager().createPreferenceScreen(requireContext()));
        }
    }

    /** Subclass of MultiColumnSettings to inject dependencies and avoid native calls. */
    public static class TestMultiColumnSettings extends MultiColumnSettings {
        public TestMultiColumnSettings() {}

        @Override
        public PreferenceFragmentCompat onCreatePreferenceHeader() {
            return new TestHeaderFragment();
        }

        @Override
        public Fragment onCreateInitialDetailFragment() {
            return new FirstFakeSettingsFragment();
        }
    }

    /** Subclass of MultiColumnSettings for single column mode. */
    public static class TestSingleColumnMultiColumnSettings extends MultiColumnSettings {
        public TestSingleColumnMultiColumnSettings() {}

        @Override
        public PreferenceFragmentCompat onCreatePreferenceHeader() {
            return new TestHeaderFragment();
        }
    }

    /** Subclass of BaseSiteSettingsFragment to test dependency injection on restore. */
    public static class TestSiteSettingsFragment extends BaseSiteSettingsFragment {
        public TestSiteSettingsFragment() {}

        @Override
        public void onCreatePreferences(
                @Nullable Bundle savedInstanceState, @Nullable String rootKey) {
            setPreferenceScreen(getPreferenceManager().createPreferenceScreen(requireContext()));
        }
    }
}
