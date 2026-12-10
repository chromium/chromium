// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.graphics.Bitmap;
import android.view.LayoutInflater;
import android.view.View;

import androidx.constraintlayout.widget.ConstraintLayout;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.MockitoAnnotations;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.Callback;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.FulfillmentMode;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.CurrentTabPlacement;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.contextual_search.InputStateBuilder;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxFeatures;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.Collections;
import java.util.List;
import java.util.Set;
import java.util.function.Function;

@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class FuseboxCoordinatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AutocompleteController mAutocompleteController;
    @Mock private ComposeboxQueryControllerBridge mComposebox;
    @Mock private FuseboxMediator mMediator;
    @Mock private FuseboxSessionState mSession;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Profile mProfile;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private FuseboxMetrics mMetrics;
    @Mock private BackPressManager mBackPressManager;
    @Mock private PrefService mPrefService;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Callback<Boolean> mOnInteractionCompletedCallback;

    private Bitmap mBitmap;
    private AutocompleteInput mAutocompleteInput;
    private ActivityController<TestActivity> mActivityController;
    private ConstraintLayout mParent;
    private @Nullable View mNtpSearchBoxView;
    private FuseboxCoordinator mCoordinator;
    private OmniboxResourceProvider mResourceProvider;
    private SettableNonNullObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    private SettableNonNullObservableSupplier<List<SuggestedTabInfo>> mSuggestedTabsSupplier;
    private SettableNonNullObservableSupplier<InputState> mInputStateSupplier;
    private OneshotSupplierImpl<TemplateUrlService> mTemplateUrlServiceSupplier;
    private NullableObservableSupplier<GURL> mPreviewMatchUrlSupplier;
    private SettableNonNullObservableSupplier<Boolean> mUrlTextWrappingSupplier;

    private final Function<Tab, @Nullable Bitmap> mTabFaviconFunction = (tab) -> mBitmap;

    // Pre-initialize ByteBuddy mock classes in the SandboxClassLoader before the per-test 30s
    // timeout (BaseTimeLimitedStatement) starts. Because JUnit orders @Test methods by hashCode,
    // testNotifyOmniboxSessionEnded (-2126445701) always runs first in each SDK sandbox and
    // otherwise absorbs the entire cold-start class instrumentation and mock generation cost.
    // Note: Robolectric runs @BeforeClass before configuring ConfigurationRegistry/Looper, so
    // setUpClass() must not initialize Android GraphicsShadowPicker (Bitmap) or Handler objects.
    @BeforeClass
    public static void setUpClass() throws Exception {
        MockitoAnnotations.openMocks(new FuseboxCoordinatorUnitTest()).close();
    }

    @Before
    public void setUp() {
        mBitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
        mTabModelSelectorSupplier = ObservableSuppliers.createNonNull(mTabModelSelector);
        mSuggestedTabsSupplier = ObservableSuppliers.createNonNull(List.of());
        mInputStateSupplier = ObservableSuppliers.createNonNull(new InputStateBuilder().build());
        mTemplateUrlServiceSupplier = new OneshotSupplierImpl<>();
        mPreviewMatchUrlSupplier = ObservableSuppliers.alwaysNull();
        mUrlTextWrappingSupplier = ObservableSuppliers.createNonNull(false);

        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        lenient().doReturn(true).when(mPrefService).getBoolean(Pref.SHOW_AI_MODE_OMNIBOX_BUTTON);
        AutocompleteController.setInstanceForTesting(mAutocompleteController);

        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        Activity activity = mActivityController.get();
        mParent = new ConstraintLayout(activity);
        activity.setContentView(mParent);
        LayoutInflater.from(activity).inflate(R.layout.fusebox_layout, mParent, true);

        mResourceProvider =
                new OmniboxResourceProvider(
                        activity, BrandedColorScheme.APP_DEFAULT, mTabFaviconFunction);

        lenient().doReturn(mTabModel).when(mTabModelSelector).getCurrentModel();
        lenient().doReturn(Collections.emptyIterator()).when(mTabModel).iterator();
        lenient().doReturn(true).when(mComposebox).isFuseboxEligible();
        lenient().doReturn(mSuggestedTabsSupplier).when(mComposebox).getSuggestedTabsSupplier();
        lenient().doReturn(mInputStateSupplier).when(mComposebox).getInputStateSupplier();

        mAutocompleteInput =
                new AutocompleteInput()
                        .setPageClassification(
                                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS);

        lenient().doReturn(mProfile).when(mSession).getProfile();
        lenient().doReturn(mAutocompleteController).when(mSession).getAutocompleteController();
        lenient().doReturn(mAutocompleteInput).when(mSession).getAutocompleteInput();
        lenient().doReturn(mComposebox).when(mSession).getComposeboxQueryControllerBridge();
        lenient().doReturn(mMetrics).when(mSession).getMetrics();
        SettableNonNullObservableSupplier<@FulfillmentMode Integer> fulfillmentModeSupplier =
                ObservableSuppliers.createNonNull(FulfillmentMode.SRP);
        lenient().doReturn(fulfillmentModeSupplier).when(mSession).getFulfillmentModeSupplier();

        mCoordinator = createCoordinator(/* isForcedPhoneStyleOmnibox= */ false);
    }

    private FuseboxCoordinator createCoordinator(boolean isForcedPhoneStyleOmnibox) {
        FuseboxCoordinator coordinator =
                new FuseboxCoordinator(
                        mActivityController.get(),
                        mWindowAndroid,
                        mParent,
                        mResourceProvider,
                        mTabModelSelectorSupplier,
                        mTemplateUrlServiceSupplier,
                        mSnackbarManager,
                        /* scrimAnchorViewSupplier= */ SupplierUtils.ofNull(),
                        /* ntpSearchBoxViewSupplier= */ () -> mNtpSearchBoxView,
                        mBackPressManager,
                        isForcedPhoneStyleOmnibox);
        coordinator.setUrlTextWrappingSupplier(mUrlTextWrappingSupplier);
        coordinator.setIsFuseboxGuidedTourModeActiveSupplier(() -> false);
        coordinator.setOnInteractionCompletedCallback(mOnInteractionCompletedCallback);
        return coordinator;
    }

    @After
    public void tearDown() {
        mActivityController.close();
    }

    /** Switches to the desktop platform and re-evaluates the shared resource provider's state. */
    private void setIsDesktopPlatform() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mResourceProvider.onConfigurationChanged(
                mActivityController.get().getResources().getConfiguration());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testBeginInput_initializesMediator() {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertNotNull(mCoordinator.getMediatorForTesting());
        assertNotEquals(mMediator, mCoordinator.getMediatorForTesting());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testBeginInput_featureEnabled_noBridge() {
        doReturn(null).when(mSession).getComposeboxQueryControllerBridge();
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verify(mMediator, never()).beginInput(any());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testBeginInput_featureDisabled() {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertNull(mCoordinator.getMediatorForTesting());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void resolveCurrentTabPlacement_putCurrentTabFirst_isAboveAttachments() {
        OmniboxFeatures.setPutCurrentTabFirstForTesting(true);
        assertEquals(
                CurrentTabPlacement.ABOVE_ATTACHMENTS,
                FuseboxCoordinator.resolveCurrentTabPlacement());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void resolveCurrentTabPlacement_putCurrentTabNotFirst_isBelowAttachments() {
        OmniboxFeatures.setPutCurrentTabFirstForTesting(false);
        assertEquals(
                CurrentTabPlacement.BELOW_ATTACHMENTS,
                FuseboxCoordinator.resolveCurrentTabPlacement());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void resolveCurrentTabPlacement_scrollableCarousel_isWithAttachments() {
        OmniboxFeatures.setShowBottomSheetPopupForTesting(true);
        OmniboxFeatures.setUseCarouselForTesting(true);
        OmniboxFeatures.setUseScrollableCarouselForTesting(true);
        OmniboxFeatures.setPutCurrentTabFirstForTesting(true);
        assertEquals(
                CurrentTabPlacement.WITH_ATTACHMENTS,
                FuseboxCoordinator.resolveCurrentTabPlacement());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_FUSEBOX_POPUP_VARIATIONS)
    public void resolveCurrentTabPlacement_variationsDisabled_isWithAttachments() {
        OmniboxFeatures.setPutCurrentTabFirstForTesting(true);
        assertEquals(
                CurrentTabPlacement.WITH_ATTACHMENTS,
                FuseboxCoordinator.resolveCurrentTabPlacement());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testToolbarVisibility_featureEnabled_mediatorInitialized() {
        mCoordinator.setMediatorForTesting(mMediator);

        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        verify(mMediator).beginInput(any());

        mCoordinator.endInput();
        verify(mMediator).endInput();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testToolbarVisibility_featureEnabled_disabledByServer() {
        mCoordinator.setMediatorForTesting(mMediator);

        doReturn(false).when(mComposebox).isFuseboxEligible();
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        // We never activate the Fusebox in this scenario
        verify(mMediator, never()).beginInput(any());
        // ... but we want to be sure we reset the Fusebox UI if the user jumped tabs.
        verify(mMediator).endInput();

        clearInvocations(mMediator);

        // Ensure we still call endInput in the event the fusebox was previously active when flag
        // state changed (e.g. user jumped tabs) to properly reset UI state.
        mCoordinator.endInput();
        verify(mMediator).endInput();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testToolbarVisibility_featureEnabled() {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        // ViewHolder should be initialized as part of the init method.
        assertNotNull(mCoordinator.getViewHolderForTesting());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testToolbarVisibility_featureDisabled() {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        // Nothing should get initialized.
        assertNull(mCoordinator.getViewHolderForTesting());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    @DisableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void testToolbarVisibility_basedOnPageClassification() {
        verifyToolbarVisibilityForPageClassifications(
                Set.of(
                        PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                        PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT,
                        PageClassification.BLANK,
                        PageClassification.HOME_PAGE,
                        PageClassification.OTHER));
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT,
        ChromeFeatureList.ONE_STEP_AIM_ACCESS
    })
    public void testToolbarVisibility_basedOnPageClassification_oneStepAimAccess() {
        verifyToolbarVisibilityForPageClassifications(
                Set.of(
                        PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                        PageClassification.SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT,
                        PageClassification.BLANK,
                        PageClassification.HOME_PAGE,
                        PageClassification.OTHER,
                        PageClassification.ANDROID_SEARCH_WIDGET,
                        PageClassification.ANDROID_SHORTCUTS_WIDGET));
    }

    private void verifyToolbarVisibilityForPageClassifications(
            Set<@PageClassification Integer> supportedPageClassifications) {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mCoordinator.setMediatorForTesting(mMediator);

        for (@PageClassification int pageClass = PageClassification.MIN_VALUE;
                pageClass <= PageClassification.MAX_VALUE;
                pageClass++) {
            clearInvocations(mMediator);
            mAutocompleteInput.setPageClassification(pageClass);

            mCoordinator.beginInput(mSession);

            boolean shouldBeVisible = supportedPageClassifications.contains(pageClass);
            verify(mMediator, times(shouldBeVisible ? 1 : 0)).beginInput(any());

            mCoordinator.endInput();
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNonGoogleDse() {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mCoordinator.setMediatorForTesting(mMediator);
        doReturn(false).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        mCoordinator.beginInput(mSession);
        mTemplateUrlServiceSupplier.set(mTemplateUrlService);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mMediator).endInput();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testDestroyBeforeTemplateUrlServiceAvailable_doesNotAddObserver() {
        mCoordinator.destroy();
        mTemplateUrlServiceSupplier.set(mTemplateUrlService);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        verify(mTemplateUrlService, never()).addObserver(mCoordinator);
        verify(mTemplateUrlService, never()).removeObserver(mCoordinator);
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNtpAiModeButtonPress() {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mCoordinator.setMediatorForTesting(mMediator);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);

        mCoordinator.beginInput(mSession);
        verify(mMediator).beginInput(any());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testNotifyOmniboxSessionEnded() {
        mCoordinator.setMediatorForTesting(mMediator);
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        mCoordinator.notifyOmniboxSessionEnded(true);

        verify(mMetrics)
                .notifyOmniboxSessionEnded(eq(true), anyInt(), anyInt(), anyInt(), anyInt(), any());
        verify(mMediator).onUserNavigated();

        mCoordinator.endInput();
        clearInvocations(mMetrics, mMediator);

        mCoordinator.beginInput(mSession);
        mCoordinator.notifyOmniboxSessionEnded(false);

        verify(mMetrics)
                .notifyOmniboxSessionEnded(
                        eq(false), anyInt(), anyInt(), anyInt(), anyInt(), any());
        verify(mMediator, never()).onUserNavigated();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testPopupDismissed_noPopupItemSelected_plusButtonFocused() {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mCoordinator.setMediatorForTesting(mMediator);
        doReturn(false).when(mMediator).wasPopupItemSelected();

        var viewHolder = assumeNonNull(mCoordinator.getViewHolderForTesting());
        viewHolder.plusButton.setVisibility(View.VISIBLE);
        mCoordinator.onContextPopupDismissed();

        verify(mMediator).onPopupDismissed();
        assertTrue(viewHolder.plusButton.isFocused());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testPopupDismissed_popupItemSelected_plusButtonNotFocused() {
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        mCoordinator.setMediatorForTesting(mMediator);
        doReturn(true).when(mMediator).wasPopupItemSelected();

        var viewHolder = assumeNonNull(mCoordinator.getViewHolderForTesting());
        viewHolder.plusButton.setVisibility(View.VISIBLE);
        mCoordinator.onContextPopupDismissed();

        verify(mMediator).onPopupDismissed();
        assertFalse(viewHolder.plusButton.isFocused());
    }

    @Test
    public void testResetToSearchMode() {
        mCoordinator.setMediatorForTesting(mMediator);
        mCoordinator.resetToSearchMode();
        verify(mMediator).activateSearchMode();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testDseChangedToNonGoogleDuringSession() {
        // Start with Google DSE.
        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        mTemplateUrlServiceSupplier.set(mTemplateUrlService);
        mCoordinator.setMediatorForTesting(mMediator);
        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        // Verify session is active (beginInput was called on mediator).
        verify(mMediator).beginInput(any());

        // Now DSE changes to non-Google.
        doReturn(false).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        mCoordinator.onTemplateURLServiceChanged();

        // Verify that resetToSearchMode() / activateSearchMode() was called first.
        verify(mMediator).activateSearchMode();
        // Verify that endInput() was called.
        verify(mMediator).endInput();
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testBeginInput_setsCompactStateEarlyIfEligible() {
        assertEquals(
                FuseboxState.DISABLED, mCoordinator.getFuseboxStateSupplier().get().intValue());
        mCoordinator.beginInput(mSession);
        assertEquals(FuseboxState.COMPACT, mCoordinator.getFuseboxStateSupplier().get().intValue());
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testBeginInput_remainsDisabledStateIfFeatureDisabled() {
        assertEquals(
                FuseboxState.DISABLED, mCoordinator.getFuseboxStateSupplier().get().intValue());
        mCoordinator.beginInput(mSession);
        assertEquals(
                FuseboxState.DISABLED, mCoordinator.getFuseboxStateSupplier().get().intValue());
    }

    @Test
    public void testGetFuseboxLayoutMode_normalStyleOnPhone() {
        assertEquals(
                FuseboxLayoutMode.TOOLBAR,
                mCoordinator.getFuseboxLayoutModeSupplier().get().intValue());
    }

    @Test
    public void testGetFuseboxLayoutMode_normalStyleOnDesktop() {
        setIsDesktopPlatform();

        FuseboxCoordinator desktopCoordinator =
                createCoordinator(/* isForcedPhoneStyleOmnibox= */ false);

        assertEquals(
                FuseboxLayoutMode.SUGGESTIONS_POPOVER,
                desktopCoordinator.getFuseboxLayoutModeSupplier().get().intValue());
    }

    @Test
    public void testGetFuseboxLayoutMode_forcedPhoneStyleOnDesktop() {
        setIsDesktopPlatform();

        FuseboxCoordinator forcedCoordinator =
                createCoordinator(/* isForcedPhoneStyleOmnibox= */ true);

        assertEquals(
                FuseboxLayoutMode.TOOLBAR,
                forcedCoordinator.getFuseboxLayoutModeSupplier().get().intValue());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testResolveFloatingRectProvider_standbyNoFocusWithVisibleNtpSearchBox() {
        View ntpSearchBoxView = new View(mActivityController.get());
        mActivityController.get().setContentView(ntpSearchBoxView);
        mNtpSearchBoxView = ntpSearchBoxView;
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);

        mCoordinator.beginInput(mSession);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        var ntpRectProvider = mCoordinator.resolveFloatingRectProvider();
        assertNotNull(ntpRectProvider);

        // When transitioning to ENABLED, it should switch back to the toolbar rect provider.
        mAutocompleteInput.setAutocompleteState(AutocompleteState.ENABLED);
        var toolbarRectProvider = mCoordinator.resolveFloatingRectProvider();
        assertNotEquals(ntpRectProvider, toolbarRectProvider);

        // When back in STANDBY_NO_FOCUS, if NTP search box is invisible (alpha 0), use toolbar.
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);
        ntpSearchBoxView.setAlpha(0f);
        assertEquals(toolbarRectProvider, mCoordinator.resolveFloatingRectProvider());

        // If the NTP search box is not shown, use toolbar.
        ntpSearchBoxView.setAlpha(1f);
        ntpSearchBoxView.setVisibility(View.GONE);
        assertEquals(toolbarRectProvider, mCoordinator.resolveFloatingRectProvider());
    }
}
