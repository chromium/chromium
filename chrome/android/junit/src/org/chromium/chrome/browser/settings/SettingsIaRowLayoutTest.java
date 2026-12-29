// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.view.LayoutInflater;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;

import androidx.appcompat.content.res.AppCompatResources;
import androidx.preference.Preference;
import androidx.preference.PreferenceViewHolder;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.sync.settings.SignInPreference;
import org.chromium.components.browser_ui.settings.ChromeBasePreference;
import org.chromium.components.browser_ui.widget.TestRecyclerViewAdapter;
import org.chromium.components.browser_ui.widget.containment.ContainerStyle;
import org.chromium.components.browser_ui.widget.containment.ContainmentItemController;
import org.chromium.components.browser_ui.widget.containment.ContainmentItemDecoration;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.sync.SyncService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for Settings IA top-level row heights and vertical padding. */
@RunWith(BaseRobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class SettingsIaRowLayoutTest {
    private static final int MEASURE_WIDTH_PX = 1080;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private ProfileDataCache mProfileDataCache;
    @Mock private AccountManagerFacade mAccountManagerFacade;
    @Mock private SigninManager mSigninManager;
    @Mock private SyncService mSyncService;
    @Mock private UserPrefs.Natives mUserPrefsJni;
    @Mock private PrefService mPrefService;
    @Mock private RecyclerView.State mRecyclerState;
    @Mock private Canvas mCanvas;

    private ActivityController<Activity> mActivityController;
    private Activity mActivity;
    private int mExpectedVerticalPaddingPx;
    private int mExpectedSingleLineHeightPx;
    private int mExpectedTwoLineHeightPx;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(Activity.class);
        mActivity = mActivityController.setup().get();
        mActivity.setTheme(R.style.Theme_Chromium_Settings);
        Resources res = mActivity.getResources();
        mExpectedVerticalPaddingPx =
                res.getDimensionPixelSize(R.dimen.settings_ia_row_vertical_padding);
        mExpectedSingleLineHeightPx =
                res.getDimensionPixelSize(R.dimen.settings_ia_row_single_line_min_height);
        mExpectedTwoLineHeightPx =
                2 * mExpectedVerticalPaddingPx
                        + res.getDimensionPixelSize(R.dimen.settings_ia_row_title_min_height)
                        + res.getDimensionPixelSize(R.dimen.settings_ia_row_summary_min_height);
    }

    @After
    public void tearDown() {
        mActivityController.destroy();
    }

    @Test
    public void testDimensMatchSpec() {
        Resources res = mActivity.getResources();
        float density = res.getDisplayMetrics().density;
        assertEquals(12, Math.round(mExpectedVerticalPaddingPx / density));
        assertEquals(64, Math.round(mExpectedSingleLineHeightPx / density));
        assertEquals(68, Math.round(mExpectedTwoLineHeightPx / density));
    }

    @Test
    public void testSettingsIaPreference_singleLineHeightAndPadding() {
        ChromeBasePreference pref = createSettingsIaPreference();
        pref.setTitle("Downloads");
        pref.setIcon(SettingsIconFactory.createForKey(mActivity, MainSettings.PREF_DOWNLOADS));

        View view = bindAndMeasureSettingsIaPreference(pref);

        assertEquals(mExpectedVerticalPaddingPx, view.getPaddingTop());
        assertEquals(mExpectedVerticalPaddingPx, view.getPaddingBottom());
        assertEquals(mExpectedSingleLineHeightPx, view.getMeasuredHeight());
    }

    @Test
    public void testSettingsIaPreference_twoLineHeightAndPadding() {
        ChromeBasePreference pref = createSettingsIaPreference();
        pref.setTitle("Privacy and security");
        pref.setSummary("Browsing data, safety check");
        pref.setIcon(SettingsIconFactory.createForKey(mActivity, MainSettings.PREF_PRIVACY));

        View view = bindAndMeasureSettingsIaPreference(pref);

        assertEquals(mExpectedVerticalPaddingPx, view.getPaddingTop());
        assertEquals(mExpectedVerticalPaddingPx, view.getPaddingBottom());
        assertEquals(mExpectedTwoLineHeightPx, view.getMeasuredHeight());
    }

    @Test
    public void testSettingsIaPreference_googleServicesClampsIconToSingleLineHeight() {
        ChromeBasePreference pref = createSettingsIaPreference();
        pref.setTitle("Google services");
        Drawable icon =
                AppCompatResources.getDrawable(
                        mActivity, R.drawable.ic_google_services_48dp_with_bg);
        pref.setIcon(icon);

        View view = bindAndMeasureSettingsIaPreference(pref);

        assertEquals(mExpectedVerticalPaddingPx, view.getPaddingTop());
        assertEquals(mExpectedVerticalPaddingPx, view.getPaddingBottom());
        assertEquals(mExpectedSingleLineHeightPx, view.getMeasuredHeight());
    }

    @Test
    public void testSettingsIaPreference_containmentDoesNotOverrideVerticalPadding() {
        ChromeBasePreference singleLinePref = createSettingsIaPreference();
        singleLinePref.setTitle("Downloads");
        singleLinePref.setIcon(
                SettingsIconFactory.createForKey(mActivity, MainSettings.PREF_DOWNLOADS));
        ChromeBasePreference twoLinePref = createSettingsIaPreference();
        twoLinePref.setTitle("Privacy and security");
        twoLinePref.setSummary("Browsing data, safety check");
        twoLinePref.setIcon(SettingsIconFactory.createForKey(mActivity, MainSettings.PREF_PRIVACY));

        View singleLineView = bindAndMeasureSettingsIaPreference(singleLinePref);
        View twoLineView = bindAndMeasureSettingsIaPreference(twoLinePref);
        singleLineView.setLayoutParams(
                new RecyclerView.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        twoLineView.setLayoutParams(
                new RecyclerView.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        ContainmentItemController controller = new ContainmentItemController(mActivity);
        ArrayList<ContainerStyle> styles =
                controller.generatePreferenceStyles(
                        new ArrayList<>(List.of(singleLinePref, twoLinePref)));
        ContainmentItemDecoration decoration = new ContainmentItemDecoration(controller);
        decoration.updatePreferenceStyles(styles);

        RecyclerView recyclerView = new RecyclerView(mActivity);
        recyclerView.setLayoutManager(new LinearLayoutManager(mActivity));
        recyclerView.addItemDecoration(decoration);
        recyclerView.setAdapter(TestRecyclerViewAdapter.withViews(singleLineView, twoLineView));
        RobolectricUtil.measureAndLayout(recyclerView, MEASURE_WIDTH_PX, 400);

        decoration.onDraw(mCanvas, recyclerView, mRecyclerState);

        assertEquals(mExpectedVerticalPaddingPx, singleLineView.getPaddingTop());
        assertEquals(mExpectedVerticalPaddingPx, singleLineView.getPaddingBottom());
        assertEquals(mExpectedVerticalPaddingPx, twoLineView.getPaddingTop());
        assertEquals(mExpectedVerticalPaddingPx, twoLineView.getPaddingBottom());
    }

    @Test
    public void testSettingsIaPreference_managedDisclaimerShownWhenControlledByPolicy() {
        ChromeBasePreference pref = createManagedSearchEnginePreference();

        View view = bindAndMeasureSettingsIaPreference(pref);

        assertEquals(View.GONE, view.findViewById(R.id.icon_frame).getVisibility());
        assertEquals(View.VISIBLE, view.findViewById(R.id.managed_disclaimer_text).getVisibility());
        assertEquals(mExpectedVerticalPaddingPx, view.getPaddingTop());
        assertEquals(mExpectedVerticalPaddingPx, view.getPaddingBottom());
    }

    @Test
    public void testSettingsIaPreference_recycledManagedRowHidesDisclaimerForUnmanagedRow() {
        ChromeBasePreference managedPref = createManagedSearchEnginePreference();
        ChromeBasePreference unmanagedPref = createSettingsIaPreference();
        unmanagedPref.setTitle("Downloads");
        unmanagedPref.setIcon(
                SettingsIconFactory.createForKey(mActivity, MainSettings.PREF_DOWNLOADS));
        // Both rows share a layout, so RecyclerView can rebind one row's view holder to the other.
        assertEquals(managedPref.getLayoutResource(), unmanagedPref.getLayoutResource());

        View view =
                LayoutInflater.from(mActivity)
                        .inflate(managedPref.getLayoutResource(), null, false);
        PreferenceViewHolder holder = PreferenceViewHolder.createInstanceForTests(view);
        managedPref.onBindViewHolder(holder);
        assertEquals(View.VISIBLE, view.findViewById(R.id.managed_disclaimer_text).getVisibility());

        unmanagedPref.onBindViewHolder(holder);
        measureRow(view);

        assertEquals(View.GONE, view.findViewById(R.id.managed_disclaimer_text).getVisibility());
        assertEquals(View.VISIBLE, view.findViewById(R.id.icon_frame).getVisibility());
        assertEquals(mExpectedSingleLineHeightPx, view.getMeasuredHeight());
    }

    @Test
    public void testSignInPreference_twoLineHeightAndPaddingUnderSettingsIa() {
        View view =
                bindAndMeasureSignInPreference(
                        "Jane Doe", "jane@example.com", false, /* useSettingsIaRowSizing= */ true);

        View textContainer = (View) view.findViewById(android.R.id.title).getParent();
        assertEquals(mExpectedVerticalPaddingPx, textContainer.getPaddingTop());
        assertEquals(mExpectedVerticalPaddingPx, textContainer.getPaddingBottom());
        assertEquals(mExpectedTwoLineHeightPx, view.getMeasuredHeight());
    }

    @Test
    public void testSignInPreference_singleLineHeightAndPaddingUnderSettingsIa() {
        View view =
                bindAndMeasureSignInPreference(
                        "Jane Doe", "", false, /* useSettingsIaRowSizing= */ true);

        View textContainer = (View) view.findViewById(android.R.id.title).getParent();
        assertEquals(mExpectedVerticalPaddingPx, textContainer.getPaddingTop());
        assertEquals(mExpectedVerticalPaddingPx, textContainer.getPaddingBottom());
        assertEquals(mExpectedSingleLineHeightPx, view.getMeasuredHeight());
    }

    @Test
    public void testSignInPreference_aiTierRingKeepsSpecHeightsUnderSettingsIa() {
        View twoLineView =
                bindAndMeasureSignInPreference(
                        "Jane Doe", "jane@example.com", true, /* useSettingsIaRowSizing= */ true);
        View singleLineView =
                bindAndMeasureSignInPreference(
                        "Jane Doe", "", true, /* useSettingsIaRowSizing= */ true);

        assertEquals(mExpectedTwoLineHeightPx, twoLineView.getMeasuredHeight());
        assertEquals(mExpectedSingleLineHeightPx, singleLineView.getMeasuredHeight());
    }

    @Test
    public void testSignInPreference_withoutSettingsIaRowSizingKeepsLegacyAccountRowPadding() {
        View view =
                bindAndMeasureSignInPreference(
                        "Jane Doe", "jane@example.com", false, /* useSettingsIaRowSizing= */ false);

        View textContainer = (View) view.findViewById(android.R.id.title).getParent();
        float density = mActivity.getResources().getDisplayMetrics().density;
        assertEquals(16, Math.round(textContainer.getPaddingTop() / density));
        assertEquals(18, Math.round(textContainer.getPaddingBottom() / density));
    }

    private ChromeBasePreference createSettingsIaPreference() {
        ChromeBasePreference pref = new ChromeBasePreference(mActivity);
        pref.setLayoutResource(R.layout.settings_ia_preference);
        return pref;
    }

    private ChromeBasePreference createManagedSearchEnginePreference() {
        ChromeBasePreference pref = new ChromeBasePreference(mActivity);
        pref.setTitle("Search engine");
        pref.setSummary("Google");
        pref.setIcon(SettingsIconFactory.createForKey(mActivity, MainSettings.PREF_SEARCH_ENGINE));
        pref.setManagedPreferenceDelegate(
                new ChromeManagedPreferenceDelegate(mProfile) {
                    @Override
                    public boolean isPreferenceControlledByPolicy(Preference preference) {
                        return true;
                    }
                });
        // Mirrors MainSettings#applyRowLayouts running after setManagedPreferenceDelegate.
        pref.setLayoutResource(R.layout.settings_ia_preference);
        return pref;
    }

    private View bindAndMeasureSettingsIaPreference(ChromeBasePreference pref) {
        View view = LayoutInflater.from(mActivity).inflate(pref.getLayoutResource(), null, false);
        pref.onBindViewHolder(PreferenceViewHolder.createInstanceForTests(view));
        measureRow(view);
        return view;
    }

    private View bindAndMeasureSignInPreference(
            String title,
            String summary,
            boolean aiTierRingEnabled,
            boolean useSettingsIaRowSizing) {
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefService);
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManager);
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        when(mProfileDataCache.isAiTierRingEnabled()).thenReturn(aiTierRingEnabled);

        SignInPreference pref = new SignInPreference(mActivity, null);
        pref.initialize(mProfile, mProfileDataCache, mAccountManagerFacade, () -> null);
        pref.setUseSettingsIaRowSizing(useSettingsIaRowSizing);
        pref.setTitle(title);
        pref.setSummary(summary);

        View view = LayoutInflater.from(mActivity).inflate(pref.getLayoutResource(), null, false);
        pref.onBindViewHolder(PreferenceViewHolder.createInstanceForTests(view));
        measureRow(view);
        return view;
    }

    private static void measureRow(View view) {
        view.measure(
                MeasureSpec.makeMeasureSpec(MEASURE_WIDTH_PX, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
        view.layout(0, 0, view.getMeasuredWidth(), view.getMeasuredHeight());
    }
}
