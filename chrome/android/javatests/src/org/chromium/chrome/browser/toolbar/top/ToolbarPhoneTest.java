// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.top;

import static androidx.test.espresso.matcher.ViewMatchers.withEffectiveVisibility;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.hamcrest.Matchers.equalTo;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.content.res.Resources;
import android.graphics.Canvas;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.view.View;
import android.view.ViewGroup;

import androidx.annotation.ColorInt;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.core.graphics.ColorUtils;
import androidx.test.espresso.matcher.ViewMatchers.Visibility;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.CallbackUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameterBefore;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.omnibox.LocationBarBackgroundDrawable;
import org.chromium.chrome.browser.omnibox.LocationBarCoordinator;
import org.chromium.chrome.browser.omnibox.SearchEngineService;
import org.chromium.chrome.browser.omnibox.status.StatusProperties.StatusIconResource;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.IncognitoStateProvider;
import org.chromium.chrome.browser.theme.ThemeColorProvider;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.ToolbarPositionAndSource;
import org.chromium.chrome.browser.toolbar.back_button.BackButtonCoordinator;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButton;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButtonCoordinator;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonData.ButtonSpec;
import org.chromium.chrome.browser.toolbar.optional_button.ButtonDataImpl;
import org.chromium.chrome.browser.toolbar.optional_button.OptionalButtonCoordinator;
import org.chromium.chrome.browser.toolbar.settings.AddressBarPreference;
import org.chromium.chrome.browser.toolbar.signin_button.SigninButtonCoordinator;
import org.chromium.chrome.browser.toolbar.top.ToolbarPhone.VisualState;
import org.chromium.chrome.browser.ui.theme.ChromeSemanticColorUtils;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.BottomBarTestUtils;
import org.chromium.chrome.test.util.NewTabPageTestUtils;
import org.chromium.chrome.test.util.OmniboxTestUtils;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.styles.IncognitoColors;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.search_engines.AiModeButtonUiConfig;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.ui.test.util.NightModeTestUtils.NightModeParams;

/** Instrumentation tests for {@link ToolbarPhone}. */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Restriction(DeviceFormFactor.PHONE)
public class ToolbarPhoneTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Mock private MenuButtonCoordinator mMenuButtonCoordinator;

    @Mock private Runnable mClearOmniboxFocus;
    @Mock private Runnable mRequestRenderRunnable;
    @Mock ThemeColorProvider mThemeColorProvider;
    @Mock IncognitoStateProvider mIncognitoStateProvider;
    @Mock LocationBarBackgroundDrawable mLocationbarBackgroundDrawable;
    @Mock OptionalButtonCoordinator mOptionalButtonCoordinator;
    @Mock SigninButtonCoordinator mSigninButtonCoordinator;
    @Mock private SearchEngineService mSearchEngineService;

    private final Canvas mCanvas = new Canvas();
    private ToolbarPhone mToolbar;
    private View mToolbarButtonsContainer;
    private MenuButton mMenuButton;
    private OmniboxTestUtils mOmnibox;
    private TemplateUrlService mTemplateUrlService;
    private NullableObservableSupplier<AiModeButtonUiConfig> mAiModeButtonUiConfigSupplier;
    private NonNullObservableSupplier<StatusIconResource> mAiModeButtonIconSupplier;
    private WebPageStation mPage;

    @UseMethodParameterBefore(NightModeParams.class)
    public void setupNightMode(boolean nightModeEnabled) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeNightModeTestUtils.setUpNightModeForChromeActivity(nightModeEnabled);
                });
    }

    @BeforeClass
    public static void setUpBeforeActivityLaunched() {
        ChromeNightModeTestUtils.setUpNightModeBeforeChromeActivityLaunched();
    }

    @Before
    public void setUp() {
        mPage = mActivityTestRule.startOnBlankPage();
        Profile profile = mActivityTestRule.getProfile(false);
        TemplateUrlService originalService =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            mAiModeButtonUiConfigSupplier = ObservableSuppliers.createNullable();
                            mAiModeButtonIconSupplier =
                                    ObservableSuppliers.createNonNull(
                                            new StatusIconResource(
                                                    R.drawable.ic_search_spark_24dp,
                                                    Resources.ID_NULL));
                            return TemplateUrlServiceFactory.getForProfile(profile);
                        });
        mTemplateUrlService = spy(originalService);
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        mToolbar = mActivityTestRule.getActivity().findViewById(R.id.toolbar);
        mToolbarButtonsContainer = mToolbar.findViewById(R.id.toolbar_buttons);
        mOmnibox = new OmniboxTestUtils(mActivityTestRule.getActivity());
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (ChromeSharedPreferences.getInstance()
                            .contains(ChromePreferenceKeys.TOOLBAR_TOP_ANCHORED)) {
                        // Sync both prefs to top first so removeKey does not write the shared pref
                        // back, then clear LocalStatePrefs after shared pref listeners have run.
                        AddressBarPreference.setToolbarPositionAndSource(
                                ToolbarPositionAndSource.TOP_SETTINGS);
                        ChromeSharedPreferences.getInstance()
                                .removeKey(ChromePreferenceKeys.TOOLBAR_TOP_ANCHORED);
                        LocalStatePrefs.get().clearPref(Pref.IS_OMNIBOX_IN_BOTTOM_POSITION);
                        ToolbarPositionController.resetCachedToolbarConfigurationForTesting();
                    }
                });
    }

    @Test
    @MediumTest
    public void testDrawTabSwitcherAnimation_menuButtonDrawn() {
        mMenuButton = mToolbar.findViewById(R.id.menu_button_wrapper);
        mToolbar.setMenuButtonCoordinatorForTesting(mMenuButtonCoordinator);
        doReturn(mMenuButton).when(mMenuButtonCoordinator).getMenuButton();
        doReturn(true).when(mMenuButtonCoordinator).isVisible();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.drawWithoutBackground(mCanvas);
                    verify(mMenuButtonCoordinator)
                            .drawTabSwitcherAnimationOverlay(
                                    mToolbarButtonsContainer, mCanvas, 255);

                    mToolbar.setTextureCaptureMode(true);
                    mToolbar.draw(mCanvas);
                    verify(mMenuButtonCoordinator, times(2))
                            .drawTabSwitcherAnimationOverlay(
                                    mToolbarButtonsContainer, mCanvas, 255);
                    mToolbar.setTextureCaptureMode(false);
                });
    }

    @Test
    @MediumTest
    @DisabledTest(message = "Proabably never worked. crbug.com/446200399")
    public void testFocusAnimation_menuButtonHidesAndShows() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.onUrlFocusChange(true);
                });
        waitForView(withId(R.id.menu_button_wrapper), withEffectiveVisibility(Visibility.GONE));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.onUrlFocusChange(false);
                });
        waitForView(withId(R.id.menu_button_wrapper), withEffectiveVisibility(Visibility.VISIBLE));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":keep_app_menu_in_toolbar/true")
    public void testBackButtonVisibility_ntp() {
        mPage.openNewTabFast();
        BackButtonCoordinator mockBackButtonCoordinator = mock(BackButtonCoordinator.class);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.setBackButtonCoordinatorForTesting(mockBackButtonCoordinator);
                    assertTrue(mToolbar.isLocationBarShownInNtp());
                    assertFalse(mToolbar.urlHasFocus());

                    mToolbar.updateButtonVisibility();

                    verify(mockBackButtonCoordinator).setVisibility(false);
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":keep_app_menu_in_toolbar/true")
    public void testBackButtonVisibility_regularPage() {
        BackButtonCoordinator mockBackButtonCoordinator = mock(BackButtonCoordinator.class);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.setBackButtonCoordinatorForTesting(mockBackButtonCoordinator);
                    assertFalse(mToolbar.isLocationBarShownInNtp());
                    assertFalse(mToolbar.urlHasFocus());

                    mToolbar.updateButtonVisibility();

                    verify(mockBackButtonCoordinator).setVisibility(true);
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":keep_app_menu_in_toolbar/true")
    public void testBackButtonVisibility_focused() {
        BackButtonCoordinator mockBackButtonCoordinator = mock(BackButtonCoordinator.class);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.onUrlFocusChange(true);
                    mToolbar.setBackButtonCoordinatorForTesting(mockBackButtonCoordinator);
                    assertFalse(mToolbar.isLocationBarShownInNtp());
                    assertTrue(mToolbar.urlHasFocus());

                    mToolbar.updateButtonVisibility();

                    verify(mockBackButtonCoordinator).setVisibility(false);
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR + ":keep_app_menu_in_toolbar/true")
    public void testBackButtonVisibility_urlExpansion() {
        BackButtonCoordinator mockBackButtonCoordinator = mock(BackButtonCoordinator.class);
        mToolbar.setBackButtonCoordinatorForTesting(mockBackButtonCoordinator);
        when(mockBackButtonCoordinator.isVisible()).thenReturn(true);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.onUrlFocusChange(true);
                });

        verify(mockBackButtonCoordinator, atLeastOnce()).setVisibility(false);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testLocationBarLengthWithOptionalButton() {
        // The purpose of this test is to document the expected behavior for setting
        // paddings and sizes of toolbar elements based on the visibility of the menu button.
        // This test fails if View#isShown() is used to determine visibility.
        // See https://crbug.com/40748221 for an example when it caused an issue.
        Drawable drawable =
                AppCompatResources.getDrawable(
                        mActivityTestRule.getActivity(), R.drawable.ic_toolbar_share_offset_24dp);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Has to be created on the main thread.
                    MenuButtonCoordinator realMenuButtonCoordinator =
                            new MenuButtonCoordinator(
                                    mActivityTestRule.getActivity(),
                                    new OneshotSupplierImpl<>(),
                                    new BrowserStateBrowserControlsVisibilityDelegate(
                                            ObservableSuppliers.alwaysFalse()),
                                    mActivityTestRule.getActivity().getWindowAndroid(),
                                    mClearOmniboxFocus,
                                    mRequestRenderRunnable,
                                    true,
                                    SupplierUtils.alwaysFalse(),
                                    mThemeColorProvider,
                                    mIncognitoStateProvider,
                                    SupplierUtils.ofNull(),
                                    CallbackUtils.emptyRunnable(),
                                    R.id.menu_button_wrapper,
                                    null,
                                    /* isWebApp= */ false);
                    mToolbar.setMenuButtonCoordinatorForTesting(realMenuButtonCoordinator);
                    mToolbar.updateOptionalButton(
                            new ButtonDataImpl(
                                    /* canShow= */ false,
                                    /* isEnabled= */ false,
                                    new ButtonSpec.Builder(
                                                    drawable,
                                                    mActivityTestRule
                                                            .getActivity()
                                                            .getString(R.string.share),
                                                    /* supportsTinting= */ false)
                                            .build()));
                    // Make sure the button is visible in the beginning of the test.
                    assertEquals(true, realMenuButtonCoordinator.isVisible());

                    // Make the ancestors of the menu button invisible.
                    mToolbarButtonsContainer.setVisibility(View.INVISIBLE);

                    // Ancestor's invisibility doesn't affect menu button's visibility.
                    assertEquals(
                            "Menu button should be visible even if its parents are not",
                            true,
                            realMenuButtonCoordinator.isVisible());
                    float offsetWhenParentInvisible =
                            mToolbar.getLocationBarWidthOffsetForOptionalButton();

                    // Make menu's ancestors visible.
                    mToolbarButtonsContainer.setVisibility(View.VISIBLE);
                    assertEquals(true, realMenuButtonCoordinator.isVisible());
                    float offsetWhenParentVisible =
                            mToolbar.getLocationBarWidthOffsetForOptionalButton();

                    assertEquals(
                            "Offset should be the same even if menu button's parents are invisible "
                                    + "if it is visible",
                            offsetWhenParentInvisible,
                            offsetWhenParentVisible,
                            0);

                    // Confidence check that the offset is different when menu button is invisible.
                    realMenuButtonCoordinator.getMenuButton().setVisibility(View.INVISIBLE);
                    assertEquals(false, realMenuButtonCoordinator.isVisible());
                    float offsetWhenButtonInvisible =
                            mToolbar.getLocationBarWidthOffsetForOptionalButton();
                    assertNotEquals(
                            "Offset should be different when menu button is invisible",
                            offsetWhenButtonInvisible,
                            offsetWhenParentVisible);
                });
    }

    @Test
    @MediumTest
    @DisableIf.Build(
            sdk_equals = Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
            message = "crbug.com/351025374")
    public void testToolbarColorSameAsSuggestionColorWhenFocus_activeColorOmnibox() {
        LocationBarCoordinator locationBarCoordinator =
                (LocationBarCoordinator) mToolbar.getLocationBar();
        OmniboxResourceProvider resourceProvider = mToolbar.getOmniboxResourceProviderForTesting();
        ColorDrawable toolbarBackgroundDrawable = mToolbar.getBackgroundDrawable();
        mToolbar.setLocationBarBackgroundDrawableForTesting(mLocationbarBackgroundDrawable);
        int nonFocusedRadius =
                mActivityTestRule
                        .getActivity()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.modern_toolbar_background_corner_radius);
        int focusedRadius =
                mActivityTestRule
                        .getActivity()
                        .getResources()
                        .getDimensionPixelSize(R.dimen.omnibox_suggestion_bg_round_corner_radius);

        // Focus on the Omnibox
        mOmnibox.requestFocus();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            toolbarBackgroundDrawable.getColor(),
                            Matchers.is(resourceProvider.getSuggestionsDropdownBackgroundColor()));
                });
        int expectedLocationBarColor =
                ThreadUtils.runOnUiThreadBlocking(
                        resourceProvider::getStandardSuggestionBackgroundColor);
        verify(mLocationbarBackgroundDrawable).setBackgroundColor(expectedLocationBarColor);
        verify(mLocationbarBackgroundDrawable, atLeastOnce()).setCornerRadius(focusedRadius);

        // Clear focus on the Omnibox
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    locationBarCoordinator.getPhoneCoordinator().getViewForDrawing().clearFocus();
                });
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            toolbarBackgroundDrawable.getColor(),
                            Matchers.not(resourceProvider.getSuggestionsDropdownBackgroundColor()));
                });
        verify(mLocationbarBackgroundDrawable, atLeastOnce()).setBackgroundColor(anyInt());
        verify(mLocationbarBackgroundDrawable, atLeastOnce()).setCornerRadius(nonFocusedRadius);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOptionalButton_NotDrawnWhenZeroWidth() {
        Drawable drawable =
                AppCompatResources.getDrawable(
                        mActivityTestRule.getActivity(), R.drawable.ic_toolbar_share_offset_24dp);
        ButtonData buttonData =
                new ButtonDataImpl(
                        /* canShow= */ true,
                        /* isEnabled= */ true,
                        new ButtonSpec.Builder(
                                        drawable,
                                        mActivityTestRule.getActivity().getString(R.string.share),
                                        /* supportsTinting= */ false)
                                .build());

        // Show a button, this will inflate the optional button view and create its coordinator.
        ThreadUtils.runOnUiThreadBlocking(() -> mToolbar.updateOptionalButton(buttonData));

        CriteriaHelper.pollUiThread(
                () -> {
                    View button =
                            BottomBarTestUtils.findOptionalButton(mActivityTestRule.getActivity());
                    return button != null && button.getVisibility() == View.VISIBLE;
                });

        // Replace the coordinator with a mock, and set the button to visible with 0 width.
        View optionalButtonView =
                BottomBarTestUtils.findOptionalButton(mActivityTestRule.getActivity());
        when(mOptionalButtonCoordinator.getViewForDrawing()).thenReturn(optionalButtonView);
        when(mOptionalButtonCoordinator.getViewWidth()).thenReturn(0);
        when(mOptionalButtonCoordinator.getViewVisibility()).thenReturn(View.VISIBLE);

        mToolbar.setOptionalButtonCoordinatorForTesting(mOptionalButtonCoordinator);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Draw the toolbar.
                    mToolbar.drawWithoutBackground(mCanvas);
                    // Optional button shouldn't be drawn because its width is zero.
                    verify(mOptionalButtonCoordinator, never()).getViewForDrawing();
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOptionalButton_NotDrawnWhenNotVisible() {
        Drawable drawable =
                AppCompatResources.getDrawable(
                        mActivityTestRule.getActivity(), R.drawable.ic_toolbar_share_offset_24dp);
        ButtonData buttonData =
                new ButtonDataImpl(
                        /* canShow= */ true,
                        /* isEnabled= */ true,
                        new ButtonSpec.Builder(
                                        drawable,
                                        mActivityTestRule.getActivity().getString(R.string.share),
                                        /* supportsTinting= */ false)
                                .build());

        // Show a button, this will inflate the optional button view and create its coordinator.
        ThreadUtils.runOnUiThreadBlocking(() -> mToolbar.updateOptionalButton(buttonData));

        CriteriaHelper.pollUiThread(
                () -> {
                    View button =
                            BottomBarTestUtils.findOptionalButton(mActivityTestRule.getActivity());
                    return button != null && button.getVisibility() == View.VISIBLE;
                });

        // Replace the coordinator with a mock, and set the button to gone with regular width.
        View optionalButtonView =
                BottomBarTestUtils.findOptionalButton(mActivityTestRule.getActivity());
        when(mOptionalButtonCoordinator.getViewForDrawing()).thenReturn(optionalButtonView);
        when(mOptionalButtonCoordinator.getViewWidth()).thenReturn(optionalButtonView.getWidth());
        when(mOptionalButtonCoordinator.getViewVisibility()).thenReturn(View.GONE);

        mToolbar.setOptionalButtonCoordinatorForTesting(mOptionalButtonCoordinator);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Draw the toolbar.
                    mToolbar.drawWithoutBackground(mCanvas);
                    // Optional button shouldn't be drawn because its visibility is gone.
                    verify(mOptionalButtonCoordinator, never()).getViewForDrawing();
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testOptionalButton_DrawnWhenVisible() {
        Drawable drawable =
                AppCompatResources.getDrawable(
                        mActivityTestRule.getActivity(), R.drawable.ic_toolbar_share_offset_24dp);
        ButtonData buttonData =
                new ButtonDataImpl(
                        /* canShow= */ true,
                        /* isEnabled= */ true,
                        new ButtonSpec.Builder(
                                        drawable,
                                        mActivityTestRule.getActivity().getString(R.string.share),
                                        /* supportsTinting= */ false)
                                .build());

        // Show a button, this will inflate the optional button view and create its coordinator.
        ThreadUtils.runOnUiThreadBlocking(() -> mToolbar.updateOptionalButton(buttonData));

        CriteriaHelper.pollUiThread(
                () ->
                        BottomBarTestUtils.findOptionalButton(mActivityTestRule.getActivity())
                                != null);
        waitForView(
                equalTo(BottomBarTestUtils.findOptionalButton(mActivityTestRule.getActivity())));

        // Replace the coordinator with a mock, and set the button to visible with regular width.
        View optionalButtonView =
                BottomBarTestUtils.findOptionalButton(mActivityTestRule.getActivity());
        when(mOptionalButtonCoordinator.getViewForDrawing()).thenReturn(optionalButtonView);
        when(mOptionalButtonCoordinator.getViewWidth()).thenReturn(optionalButtonView.getWidth());
        when(mOptionalButtonCoordinator.getViewVisibility()).thenReturn(View.VISIBLE);

        mToolbar.setOptionalButtonCoordinatorForTesting(mOptionalButtonCoordinator);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Draw the toolbar.
                    mToolbar.drawWithoutBackground(mCanvas);
                    // Optional button should be drawn.
                    verify(mOptionalButtonCoordinator, atLeastOnce()).getViewForDrawing();
                });
    }

    @Test
    @MediumTest
    public void testSigninButton_DrawnWhenVisible() {
        // Inflate the real view using the real coordinator.
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        Tab tab = mActivityTestRule.getActivityTab();
        NewTabPageTestUtils.waitForNtpLoaded(tab);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.getSigninButtonCoordinatorForTesting().updateButtonVisibility();
                });

        mToolbar.setSigninButtonCoordinatorForTesting(mSigninButtonCoordinator);
        View signinButtonView = mToolbar.findViewById(R.id.signin_button);
        when(mSigninButtonCoordinator.getViewForDrawing()).thenReturn(signinButtonView);
        when(mSigninButtonCoordinator.isVisible()).thenReturn(true);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.drawWithoutBackground(mCanvas);
                    // Signin button should be drawn if coordinator says it is visible.
                    verify(mSigninButtonCoordinator, atLeastOnce()).getViewForDrawing();
                });
    }

    @Test
    @MediumTest
    public void testSigninButton_NotDrawnWhenNotVisible() {
        // Inflate the real view using the real coordinator.
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        Tab tab = mActivityTestRule.getActivityTab();
        NewTabPageTestUtils.waitForNtpLoaded(tab);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.getSigninButtonCoordinatorForTesting().updateButtonVisibility();
                });

        mToolbar.setSigninButtonCoordinatorForTesting(mSigninButtonCoordinator);
        when(mSigninButtonCoordinator.isVisible()).thenReturn(false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.drawWithoutBackground(mCanvas);
                    // Signin button shouldn't be drawn if coordinator says it is not visible.
                    verify(mSigninButtonCoordinator, never()).getViewForDrawing();
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testSigninButton_followsToolbarNtpState() {
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        Tab tab = mActivityTestRule.getActivityTab();
        NewTabPageTestUtils.waitForNtpLoaded(tab);
        CriteriaHelper.pollUiThread(() -> mToolbar.isLocationBarShownInNtp());
        CriteriaHelper.pollUiThread(
                () -> mToolbar.getSigninButtonCoordinatorForTesting().isShown());

        // Leaving the NTP should update the signin button from the toolbar's visual state
        // update, the same update that shows the optional button, so both change together.
        mToolbar.setSigninButtonCoordinatorForTesting(mSigninButtonCoordinator);
        mActivityTestRule.loadUrl("about:blank");
        CriteriaHelper.pollUiThread(() -> !mToolbar.isLocationBarShownInNtp());
        ThreadUtils.runOnUiThreadBlocking(
                () -> verify(mSigninButtonCoordinator, atLeastOnce()).updateButtonVisibility());
    }

    @Test
    @MediumTest
    public void testToolbarBackgroundChange() {
        ColorDrawable toolbarBackgroundDrawable = mToolbar.getBackgroundDrawable();
        @ColorInt
        int homeSurfaceToolbarBackgroundColor =
                ColorUtils.setAlphaComponent(
                        ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(
                                mToolbar.getContext()),
                        0);

        assertEquals(false, mToolbar.isLocationBarShownInNtp());
        assertNotEquals(homeSurfaceToolbarBackgroundColor, toolbarBackgroundDrawable.getColor());

        // Load the new tab page.
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        Tab tab = mActivityTestRule.getActivityTab();
        NewTabPageTestUtils.waitForNtpLoaded(tab);
        assertEquals(true, mToolbar.isLocationBarShownInNtp());
        assertEquals(homeSurfaceToolbarBackgroundColor, toolbarBackgroundDrawable.getColor());

        // Focus on the Omnibox.
        mOmnibox.requestFocus();
        assertNotEquals(homeSurfaceToolbarBackgroundColor, toolbarBackgroundDrawable.getColor());
    }

    @Test
    @MediumTest
    @UseMethodParameter(NightModeParams.class)
    public void testRealSearchBoxAppearanceChange(boolean nightModeEnabled) {
        LocationBarCoordinator locationBarCoordinator =
                (LocationBarCoordinator) mToolbar.getLocationBar();
        int expectedEndMarginForNtp =
                mToolbar.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_url_action_offset_ntp);
        int expectedEndMargin =
                mToolbar.getResources()
                        .getDimensionPixelSize(R.dimen.location_bar_url_action_offset);

        assertEquals(false, mToolbar.isLocationBarShownInNtp());
        assertEquals(
                expectedEndMargin,
                locationBarCoordinator.getUrlActionContainerEndMarginForTesting());

        // Load the new tab page.
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        Tab tab = mActivityTestRule.getActivityTab();
        NewTabPageTestUtils.waitForNtpLoaded(tab);
        assertEquals(true, mToolbar.isLocationBarShownInNtp());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.setNtpSearchBoxScrollFractionForTesting(1);
                    mToolbar.updateLocationBarForNtp(
                            VisualState.NEW_TAB_NORMAL, /* hasFocus= */ false);
                });

        assertEquals(
                expectedEndMarginForNtp,
                locationBarCoordinator.getUrlActionContainerEndMarginForTesting());

        // Focus on the Omnibox.
        mOmnibox.requestFocus();
        assertEquals(
                expectedEndMargin,
                locationBarCoordinator.getUrlActionContainerEndMarginForTesting());
    }

    @Test
    @MediumTest
    @DisableIf.Build(sdk_equals = VERSION_CODES.TIRAMISU, message = "crbug.com/339034032")
    @DisableFeatures({ChromeFeatureList.ANDROID_BOTTOM_BAR})
    public void testToolbarBackgroundChangedWhenSearchEngineHasNoLogo() {
        when(mTemplateUrlService.doesDefaultSearchEngineHaveLogo()).thenReturn(false);

        ColorDrawable toolbarBackgroundDrawable = mToolbar.getBackgroundDrawable();
        @ColorInt
        int homeSurfaceToolbarBackgroundColor =
                ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(mToolbar.getContext());

        assertEquals(false, mToolbar.isLocationBarShownInGeneralNtp());
        assertNotEquals(homeSurfaceToolbarBackgroundColor, toolbarBackgroundDrawable.getColor());

        // Load the new tab page.
        mPage.loadPageProgrammatically(
                getOriginalNativeNtpUrl(),
                RegularNewTabPageStation.newNativeNtpWithoutLogoBuilder());
        ViewGroup fakeSearchBox = mActivityTestRule.getActivity().findViewById(R.id.search_box);
        assertEquals(true, mToolbar.isLocationBarShownInGeneralNtp());
        assertEquals(View.VISIBLE, fakeSearchBox.getVisibility());

        // Focus the Omnibox.
        mOmnibox.requestFocus();
        assertNotEquals(homeSurfaceToolbarBackgroundColor, toolbarBackgroundDrawable.getColor());
    }

    @Test
    @MediumTest
    public void testGetLocationBarOffsetForFocusAnimation() {
        // The NTP observes the AI Mode entry point config and icon, so the mock must supply them.
        doReturn(mAiModeButtonUiConfigSupplier)
                .when(mSearchEngineService)
                .getAiModeButtonUiConfigSupplier();
        doReturn(mAiModeButtonIconSupplier)
                .when(mSearchEngineService)
                .getAiModeButtonIconSupplier();
        SearchEngineService.setInstanceForTesting(mSearchEngineService);

        // Test focus on non-NTP pages.
        doReturn(true).when(mSearchEngineService).shouldShowSearchEngineLogo();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            0,
                            mToolbar.getLocationBarOffsetForFocusAnimation(/* hasFocus= */ true));
                });

        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        Tab tab = mActivityTestRule.getActivityTab();
        NewTabPageTestUtils.waitForNtpLoaded(tab);
        assertEquals(true, mToolbar.isLocationBarShownInNtp());

        // Test focus when should not show search engine logo.
        doReturn(false).when(mSearchEngineService).shouldShowSearchEngineLogo();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            0,
                            mToolbar.getLocationBarOffsetForFocusAnimation(/* hasFocus= */ true));
                });

        // Test un-focus on NTP.
        doReturn(true).when(mSearchEngineService).shouldShowSearchEngineLogo();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            0,
                            mToolbar.getLocationBarOffsetForFocusAnimation(/* hasFocus= */ false));
                });

        // Test focus on NTP.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotEquals(
                            0,
                            mToolbar.getLocationBarOffsetForFocusAnimation(/* hasFocus= */ true));
                });

        // Test pending navigation away from NTP where focus animations are disabled before commit.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    NewTabPage ntp = (NewTabPage) tab.getNativePage();
                    ntp.setUrlFocusAnimationsDisabled(/* disable= */ true);
                    assertEquals(
                            0,
                            mToolbar.getLocationBarOffsetForFocusAnimation(/* hasFocus= */ true));
                    ntp.setUrlFocusAnimationsDisabled(/* disable= */ false);
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testLocationBarNotShiftedAfterNtpUnfocus() {
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        Tab tab = mActivityTestRule.getActivityTab();
        NewTabPageTestUtils.waitForNtpLoaded(tab);
        assertTrue(mToolbar.isLocationBarShownInNtp());

        float baselineTranslationX =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mToolbar.findViewById(R.id.location_bar).getTranslationX());

        mOmnibox.requestFocus();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(
                            mToolbar.getLocationBarOffsetForFocusAnimation(/* hasFocus= */ true)
                                    < 0);
                });

        mOmnibox.clearFocus();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View locationBar = mToolbar.findViewById(R.id.location_bar);
                    assertTrue(mToolbar.hasFocus());
                    assertFalse(mToolbar.urlHasFocus());

                    mToolbar.measure(
                            View.MeasureSpec.makeMeasureSpec(
                                    mToolbar.getWidth(), View.MeasureSpec.EXACTLY),
                            View.MeasureSpec.makeMeasureSpec(
                                    mToolbar.getHeight(), View.MeasureSpec.EXACTLY));
                    assertEquals(
                            baselineTranslationX,
                            locationBar.getTranslationX(),
                            /* delta= */ 0.01f);
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_BOTTOM_BAR)
    public void testShortCircuitFocusAnimation() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BrowserControlsManager browserControlsManager =
                            mActivityTestRule.getActivity().getBrowserControlsManager();
                    browserControlsManager.setControlsPosition(
                            ControlsPosition.BOTTOM,
                            0,
                            0,
                            0,
                            browserControlsManager.getTopControlsHeight(),
                            0,
                            0);
                    mToolbar.onUrlFocusChange(true);
                    assertFalse(mToolbar.isAnimationRunningForTesting());
                    mToolbar.onUrlFocusChange(false);
                    assertFalse(mToolbar.isAnimationRunningForTesting());
                });

        CriteriaHelper.pollUiThread(() -> !mToolbar.isAnimationRunningForTesting());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BrowserControlsManager browserControlsManager =
                            mActivityTestRule.getActivity().getBrowserControlsManager();
                    browserControlsManager.setControlsPosition(
                            ControlsPosition.TOP,
                            browserControlsManager.getBottomControlsHeight(),
                            0,
                            0,
                            0,
                            0,
                            0);
                    mToolbar.onUrlFocusChange(true);
                    assertTrue(mToolbar.isAnimationRunningForTesting());
                });
    }

    @Test
    @MediumTest
    public void testHairlineShownOnNativePageWithErrorPageUnderneath() {
        // chrome://history is a native page on Android. The WebContents underneath it commits an
        // error page (there is no history WebUI on Android), which must not hide the hairline.
        mActivityTestRule.loadUrl(UrlConstants.HISTORY_URL);
        CriteriaHelper.pollUiThread(
                () -> mActivityTestRule.getActivity().getActivityTab().isNativePage());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mToolbar.updateHairlineVisibility();
                    assertTrue(mToolbar.shouldDrawHairline());
                    assertEquals(View.VISIBLE, mToolbar.getToolbarHairline().getVisibility());
                });
    }

    @Test
    @MediumTest
    public void testHairlineOnIncognitoNtp_dependsOnToolbarPosition() {
        mActivityTestRule.loadUrlInNewTab(UrlConstants.NTP_URL, /* incognito= */ true);
        CriteriaHelper.pollUiThread(
                () -> mActivityTestRule.getActivity().getActivityTab().isIncognitoBranded());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BrowserControlsManager browserControlsManager =
                            mActivityTestRule.getActivity().getBrowserControlsManager();
                    // Top-anchored: the incognito NTP intentionally blends into the toolbar.
                    assertEquals(
                            ControlsPosition.TOP, browserControlsManager.getControlsPosition());
                    mToolbar.updateHairlineVisibility();
                    assertFalse(mToolbar.shouldDrawHairline());

                    // Bottom-anchored: the hairline separates page content from the omnibox.
                    browserControlsManager.setControlsPosition(
                            ControlsPosition.BOTTOM,
                            0,
                            0,
                            0,
                            browserControlsManager.getTopControlsHeight(),
                            0,
                            0);
                    mToolbar.updateHairlineVisibility();
                    assertTrue(mToolbar.shouldDrawHairline());
                    assertEquals(View.VISIBLE, mToolbar.getToolbarHairline().getVisibility());

                    browserControlsManager.setControlsPosition(
                            ControlsPosition.TOP,
                            browserControlsManager.getBottomControlsHeight(),
                            0,
                            0,
                            0,
                            0,
                            0);
                });
    }

    @Test
    @MediumTest
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
    @EnableFeatures({
        ChromeFeatureList.ANDROID_BOTTOM_BAR,
        ChromeFeatureList.BOTTOM_CONTROLS_JANK_IMPROVEMENT,
    })
    public void testIncognitoToolbarColor_onControlsPositionChange() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        @ColorInt
        int topColor = ChromeColors.getDefaultThemeColor(activity, /* isIncognito= */ true);
        @ColorInt
        int bottomColor =
                IncognitoColors.getColorSurfaceContainerHigh(activity, /* isIncognito= */ true);
        assertNotEquals(topColor, bottomColor);

        mActivityTestRule.loadUrlInNewTab(UrlConstants.NTP_URL, /* incognito= */ true);
        ColorDrawable toolbarBackground = mToolbar.getBackgroundDrawable();
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(activity.getActivityTab(), Matchers.notNullValue());
                    Criteria.checkThat(
                            activity.getActivityTab().isIncognitoBranded(), Matchers.is(true));
                    Criteria.checkThat(toolbarBackground.getColor(), Matchers.is(topColor));
                });

        // Bottom-anchored on the incognito NTP: the toolbar matches the bottom bar surface.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AddressBarPreference.setToolbarPositionAndSource(
                            ToolbarPositionAndSource.BOTTOM_LONG_PRESS);
                    assertFalse(mToolbar.isAnimationRunningForTesting());
                });
        CriteriaHelper.pollUiThread(
                () -> Criteria.checkThat(toolbarBackground.getColor(), Matchers.is(bottomColor)));

        // Focusing and unfocusing the omnibox at the bottom keeps the bottom bar surface color.
        mOmnibox.requestFocus();
        mOmnibox.clearFocus();
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertEquals(bottomColor, toolbarBackground.getColor()));

        // Top-anchored again: the toolbar returns to the default incognito color.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AddressBarPreference.setToolbarPositionAndSource(
                            ToolbarPositionAndSource.TOP_LONG_PRESS);
                    assertFalse(mToolbar.isAnimationRunningForTesting());
                });
        CriteriaHelper.pollUiThread(
                () -> Criteria.checkThat(toolbarBackground.getColor(), Matchers.is(topColor)));
    }
}
