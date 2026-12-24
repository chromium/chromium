// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.status;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atMostOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.drawable.Drawable;
import android.os.Looper;
import android.view.ContextThemeWrapper;
import android.view.View.OnClickListener;

import com.google.android.material.color.MaterialColors;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.composeplate.ComposeplateUtils;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.FulfillmentMode;
import org.chromium.chrome.browser.omnibox.FuseboxSessionState;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider;
import org.chromium.chrome.browser.omnibox.NewTabPageDelegate;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.SearchEngineService;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridgeJni;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.status.StatusCoordinator.PageInfoAction;
import org.chromium.chrome.browser.omnibox.status.StatusMediator.StatusIconType;
import org.chromium.chrome.browser.omnibox.status.StatusProperties.PermissionIconResource;
import org.chromium.chrome.browser.omnibox.status.StatusProperties.StatusIconResource;
import org.chromium.chrome.browser.omnibox.status.StatusView.IconTransitionType;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteInput.DisplayState;
import org.chromium.components.omnibox.AutocompleteInput.SiteSearchData;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.permissions.PermissionDialogController;
import org.chromium.components.permissions.PermissionUtil;
import org.chromium.components.permissions.PermissionUtilJni;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.security_state.ConnectionSecurityLevel;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link StatusMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class StatusMediatorUnitTest {
    private static final String TAG = "StatusMediatorUnitTest";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private NewTabPageDelegate mNewTabPageDelegate;
    @Mock private LocationBarDataProvider mLocationBarDataProvider;
    @Mock private FuseboxSessionState mFuseboxSessionState;
    @Mock private SearchEngineService mSearchEngineService;
    @Mock private Profile mProfile;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private PermissionDialogController mPermissionDialogController;
    @Mock private PermissionUtil.Natives mPermissionUtilJni;
    @Mock private PageInfoIphController mPageInfoIphController;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private NavigationController mNavigationController;
    @Mock private NavigationEntry mNavigationEntry;
    @Mock private UserPrefsJni mMockUserPrefsJni;
    @Mock private PrefService mPrefs;
    @Mock private Tracker mTracker;
    @Mock private OnClickListener mOnClickListener;
    @Mock private PageInfoAction mPageInfoAction;
    @Mock private Runnable mTogglePopupCallback;
    @Mock private Runnable mOnStatusViewHiddenForPageInfoRemoval;
    @Mock private ComposeboxQueryControllerBridge.Natives mComposeboxBridgeJni;
    @Mock private LargeIconBridge.Natives mLargeIconBridgeNatives;
    @Mock private Drawable mMockFaviconDrawable;
    @Mock private TemplateUrl mTemplateUrl;
    @Mock private TemplateUrl mWikiTemplate;
    @Mock private TemplateUrl mGeminiTemplate;

    @Captor private ArgumentCaptor<PermissionDialogController.Observer> mPermissionObserverCaptor;
    @Captor private ArgumentCaptor<Callback<StatusIconResource>> mFaviconCallbackCaptor;

    private Context mContext;
    private OmniboxResourceProvider mResourceProvider;
    private WindowAndroid mWindowAndroid;
    private AutocompleteInput mAutocompleteInput;
    private PropertyModel mModel;
    private StatusMediator mMediator;

    private final OneshotSupplierImpl<TemplateUrlService> mTemplateUrlServiceSupplier =
            new OneshotSupplierImpl<>();
    private final SettableNonNullObservableSupplier<Integer> mFuseboxStateSupplier =
            ObservableSuppliers.createNonNull(FuseboxState.DISABLED);
    private final SettableNonNullObservableSupplier<Integer> mFuseboxLayoutModeSupplier =
            ObservableSuppliers.createNonNull(FuseboxLayoutMode.TOOLBAR);
    private final SettableNonNullObservableSupplier<@FulfillmentMode Integer>
            mFulfillmentModeSupplier = ObservableSuppliers.createNonNull(FulfillmentMode.SRP);

    @Before
    public void setUp() {
        SearchEngineService.setInstanceForTesting(mSearchEngineService);
        TrackerFactory.setTrackerForTests(mTracker);
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeNatives);
        lenient().doReturn(1L).when(mLargeIconBridgeNatives).init();
        UserPrefsJni.setInstanceForTesting(mMockUserPrefsJni);
        ComposeboxQueryControllerBridgeJni.setInstanceForTesting(mComposeboxBridgeJni);
        lenient().doReturn(true).when(mComposeboxBridgeJni).isFuseboxEligibleForProfile(any());
        lenient().doReturn(mPrefs).when(mMockUserPrefsJni).get(mProfile);
        lenient().doReturn(false).when(mLocationBarDataProvider).isIncognito();
        lenient()
                .doReturn(mNewTabPageDelegate)
                .when(mLocationBarDataProvider)
                .getNewTabPageDelegate();
        lenient().doReturn(mTab).when(mLocationBarDataProvider).getTab();
        lenient().doReturn(mWebContents).when(mTab).getWebContents();
        lenient().doReturn(mNavigationController).when(mWebContents).getNavigationController();

        mContext =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mResourceProvider = new OmniboxResourceProvider(mContext, BrandedColorScheme.APP_DEFAULT);
        mWindowAndroid = new WindowAndroid(mContext, /* occlusionTrackingAllowed= */ false);

        mAutocompleteInput = new AutocompleteInput();
        lenient().doReturn(mAutocompleteInput).when(mFuseboxSessionState).getAutocompleteInput();
        lenient()
                .doReturn(mFulfillmentModeSupplier)
                .when(mFuseboxSessionState)
                .getFulfillmentModeSupplier();

        mModel =
                new PropertyModel.Builder(StatusProperties.ALL_KEYS)
                        .with(StatusProperties.RESOURCE_PROVIDER, mResourceProvider)
                        .build();
        mMediator =
                new StatusMediator(
                        mResourceProvider,
                        mModel,
                        mContext,
                        mLocationBarDataProvider,
                        mPermissionDialogController,
                        mTemplateUrlServiceSupplier,
                        ObservableSuppliers.createNonNull(mProfile),
                        mPageInfoIphController,
                        mWindowAndroid,
                        mPageInfoAction,
                        mFuseboxStateSupplier,
                        mFuseboxLayoutModeSupplier,
                        mTogglePopupCallback);
        mTemplateUrlServiceSupplier.set(mTemplateUrlService);

        StatusIconResource logo =
                new StatusIconResource(R.drawable.ic_logo_googleg_20dp, /* tint= */ 0);
        mMediator.onSearchEngineIconChanged(logo);
    }

    @After
    public void tearDown() {
        mMediator.destroy();
        mWindowAndroid.destroy();
    }

    private int getModelIconID() {
        return mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes();
    }

    private void showClapperQuietIcon() {
        verify(mPermissionDialogController).addObserver(mPermissionObserverCaptor.capture());
        mPermissionObserverCaptor.getValue().showPermissionClapperQuietIcon(mWindowAndroid);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertTrue(mMediator.getPermissionStatusHandlerForTesting().isClapperQuietIconShowing());
    }

    private void showFuseboxPlusButtonIcon() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.TOOLBAR);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        assertEquals(
                StatusIconType.FUSEBOX_PLUS_BUTTON,
                mMediator.getStatusIconTypeSupplier().get().intValue());
    }

    private void showHubSearchIcon() {
        doReturn(PageClassification.ANDROID_HUB)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        assertEquals(
                StatusIconType.HUB_OR_TAB_SEARCH,
                mMediator.getStatusIconTypeSupplier().get().intValue());
    }

    @Test
    public void testPermissionIconShown() {
        verify(mPermissionDialogController).addObserver(mPermissionObserverCaptor.capture());
        PermissionDialogController.Observer observer = mPermissionObserverCaptor.getValue();

        observer.onDialogResult(
                mWindowAndroid,
                new int[] {ContentSettingsType.MEDIASTREAM_CAMERA},
                ContentSetting.ALLOW);

        StatusIconResource icon = mModel.get(StatusProperties.STATUS_ICON_RESOURCE);
        assertNotNull("Permission icon should be shown", icon);
        assertNotNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        assertEquals(IconTransitionType.ROTATE, icon.getTransitionType());
        icon.getAnimationFinishedCallback().run();
        verify(mPageInfoIphController)
                .onPermissionDialogShown(
                        any(),
                        eq(mMediator.getPermissionStatusHandlerForTesting().getIphTimeoutMs()));
    }

    @Test
    public void testClapperQuietIcon_dismissesNativePromptOnFuseboxPlusButton() {
        // Focusing the omnibox does not hide WebContents, so native must be notified to ignore the
        // quiet prompt rather than leaving Java and native out of sync.
        PermissionUtilJni.setInstanceForTesting(mPermissionUtilJni);
        showClapperQuietIcon();

        showFuseboxPlusButtonIcon();

        verify(mPermissionUtilJni).notifyQuietIconDismissed(mWebContents);
    }

    @Test
    public void testClapperQuietIcon_doesNotDismissNativePromptOnHubSearch() {
        // Entering hub/tab search hides WebContents; native PermissionRequestManager keeps the
        // request pending and re-shows the quiet icon when returning to the tab.
        PermissionUtilJni.setInstanceForTesting(mPermissionUtilJni);
        showClapperQuietIcon();

        showHubSearchIcon();

        verify(mPermissionUtilJni, never()).notifyQuietIconDismissed(any());
    }

    @Test
    public void searchEngineLogo_isGoogleLogo() {
        mMediator.beginInput(mFuseboxSessionState);
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    // OmniboxMobileParityUpdate is now always enabled
    public void searchEngineLogoPersistent() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();

        mMediator.beginInput(mFuseboxSessionState);
        mMediator.endInput();
        assertTrue(mMediator.shouldDisplaySearchEngineIcon());

        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();

        mMediator.beginInput(mFuseboxSessionState);
        mMediator.endInput();
        assertFalse(mMediator.shouldDisplaySearchEngineIcon());
    }

    @Test
    public void searchEngineLogo_onTextChanged_globeReplacesIconWhenTextIsSite() {
        mMediator.beginInput(mFuseboxSessionState);

        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        assertEquals(
                R.drawable.ic_globe_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void searchEngineLogo_onTextChanged_noGlobeReplacementWhenUrlBarTextDoesNotMatch() {
        mMediator.beginInput(mFuseboxSessionState);

        mAutocompleteInput.setPreviewMatchUrl(null);
        assertNotEquals(
                R.drawable.ic_globe_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void searchEngineLogo_onTextChanged_noGlobeReplacementWhenUrlBarTextIsEmpty() {
        mMediator.beginInput(mFuseboxSessionState);

        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mAutocompleteInput.setPreviewMatchUrl(null);
        assertNotEquals(
                R.drawable.ic_globe_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void searchEngineLogo_onTextChanged_noGlobeReplacementWhenUrlBarTextIsNtpOrEmptyGurl() {
        mMediator.beginInput(mFuseboxSessionState);

        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mAutocompleteInput.setPreviewMatchUrl(GURL.emptyGURL());
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());

        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.NTP_URL);
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void beginInput_newSessionNullUrl_clearsFavicon() {
        // Start with globe showing.
        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.beginInput(mFuseboxSessionState);
        assertEquals(R.drawable.ic_globe_24dp, getModelIconID());

        // End the session.
        mMediator.endInput();
        assertFalse(mAutocompleteInput.getPreviewMatchUrlSupplier().hasObservers());

        // Start a new session with a null preview url.
        mAutocompleteInput.setPreviewMatchUrl(null);
        mMediator.beginInput(mFuseboxSessionState);

        // The globe should be cleared since the url is null.
        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());
    }

    @Test
    public void previewUrlChanged_displayStateSuggestions_showFavicon() {
        setDisplayState(DisplayState.SUGGESTIONS);

        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.onFaviconFetched(JUnitTestGURLs.BLUE_1, mMockFaviconDrawable);

        assertEquals(
                mMockFaviconDrawable,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getDrawable(mContext));
    }

    @Test
    public void previewUrlChanged_displayStateDrafting_showFavicon() {
        setDisplayState(DisplayState.DRAFTING);

        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.onFaviconFetched(JUnitTestGURLs.BLUE_1, mMockFaviconDrawable);

        assertEquals(
                mMockFaviconDrawable,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getDrawable(mContext));
    }

    @Test
    public void previewUrlChanged_displayStateDraftingNoFocus_showFavicon() {
        setDisplayState(DisplayState.DRAFTING_NO_FOCUS);

        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.onFaviconFetched(JUnitTestGURLs.BLUE_1, mMockFaviconDrawable);

        assertEquals(
                mMockFaviconDrawable,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getDrawable(mContext));
    }

    @Test
    public void previewUrlChanged_displayStateWebsite_noFavicon() {
        setDisplayState(DisplayState.WEBSITE);

        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.onFaviconFetched(JUnitTestGURLs.BLUE_1, mMockFaviconDrawable);

        assertNotEquals(
                mMockFaviconDrawable,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getDrawable(mContext));
    }

    @Test
    public void previewUrlCleared_displayStateDrafting_showsSearchEngineLogo() {
        setDisplayState(DisplayState.DRAFTING);
        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.onFaviconFetched(JUnitTestGURLs.BLUE_1, mMockFaviconDrawable);

        mAutocompleteInput.setPreviewMatchUrl(null);

        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());
    }

    @Test
    public void searchEngineLogo_maybeUpdateStatusIconForSearchEngineIconChanges() {
        mMediator.beginInput(mFuseboxSessionState);
        mMediator.updateSecurityIcon(/* securityIcon= */ 0, /* tintList= */ 0, /* desc= */ 0);

        assertTrue(mMediator.maybeUpdateStatusIconForSearchEngineIcon());
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
    }

    @Test
    public void searchEngineLogo_shownOnIncognitoNtp() {
        doReturn(true).when(mNewTabPageDelegate).isIncognitoNewTabPageCurrentlyVisible();
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());

        mMediator.beginInput(mFuseboxSessionState);
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void testStatusText() {
        mMediator.setUnfocusedLocationBarWidth(10);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ true,
                /* pageIsPaintPreview= */ true);
        // When both states, offline, and preview are enabled, paint preview has
        // the highest priority.
        assertEquals(
                "Incorrect text for paint preview status text",
                R.string.location_bar_paint_preview_page_status,
                mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_STRING_RES));
        assertEquals(
                "Incorrect color for paint preview status text",
                MaterialColors.getColor(mContext, R.attr.colorPrimary, TAG),
                mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_COLOR));
        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.LIGHT_BRANDED_THEME);
        mMediator.setBrandedColorScheme(BrandedColorScheme.LIGHT_BRANDED_THEME);
        assertEquals(
                "Incorrect color for paint preview status text",
                mContext.getColor(R.color.locationbar_status_preview_color_dark),
                mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_COLOR));

        mModel.set(StatusProperties.STATUS_CLICK_LISTENER, ViewUtils.emptyClickListener());
        mMediator.setBackground();
        assertNotNull(mModel.get(StatusProperties.STATUS_VIEW_BACKGROUND));

        // When only offline is enabled, it should be shown.
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ true,
                /* pageIsPaintPreview= */ false);
        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.DARK_BRANDED_THEME);
        mMediator.setBrandedColorScheme(BrandedColorScheme.DARK_BRANDED_THEME);
        assertEquals(
                "Incorrect text for offline page status text",
                R.string.location_bar_verbose_status_offline,
                mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_STRING_RES));
        assertEquals(
                "Incorrect color for offline page status text",
                mContext.getColor(R.color.locationbar_status_offline_color_light),
                mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_COLOR));
        mResourceProvider.setBrandedColorScheme(BrandedColorScheme.LIGHT_BRANDED_THEME);
        mMediator.setBrandedColorScheme(BrandedColorScheme.LIGHT_BRANDED_THEME);
        assertEquals(
                "Incorrect color for offline page status text",
                mContext.getColor(R.color.locationbar_status_offline_color_dark),
                mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_COLOR));
    }

    @Test
    public void testSetUnfocusedLocationBarWidth_returnsLayoutChangeAndDefersWidth() {
        mMediator.setVerboseStatusTextMinWidth(200);
        assertFalse(mMediator.setUnfocusedLocationBarWidth(600));
        assertEquals(0, mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_WIDTH));

        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ true,
                /* pageIsPaintPreview= */ false);
        assertEquals(600, mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_WIDTH));

        // Visible before and after (true -> true).
        assertTrue(mMediator.setUnfocusedLocationBarWidth(800));
        assertEquals(800, mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_WIDTH));
        assertFalse(mMediator.setUnfocusedLocationBarWidth(800));

        // Visible -> hidden (true -> false).
        assertTrue(mMediator.setUnfocusedLocationBarWidth(100));
        assertFalse(mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_VISIBLE));

        // Hidden -> visible (false -> true).
        assertTrue(mMediator.setUnfocusedLocationBarWidth(700));
        assertTrue(mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_VISIBLE));
        assertEquals(700, mModel.get(StatusProperties.VERBOSE_STATUS_TEXT_WIDTH));
    }

    @Test
    public void testStatusIconAccessibility_hubSearch() {
        // Test default behaviour first.
        doReturn(PageClassification.NTP)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        assertEquals(
                R.string.accessibility_toolbar_view_site_info,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));

        doReturn(PageClassification.ANDROID_HUB)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertEquals(
                R.string.hub_search_status_view_back_button_icon_description,
                mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
        assertEquals(Resources.ID_NULL, mModel.get(StatusProperties.STATUS_VIEW_TOOLTIP_TEXT));
        assertNull(mModel.get(StatusProperties.STATUS_VIEW_BACKGROUND));
        assertEquals(
                R.string.accessibility_toolbar_exit_hub_search,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));
    }

    @Test
    public void testStatusIconAccessibility_tabSearchOverlay() {
        // Test default behaviour first.
        doReturn(PageClassification.NTP)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        assertEquals(
                R.string.accessibility_toolbar_view_site_info,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));

        doReturn(PageClassification.ANDROID_TAB_SEARCH_OVERLAY)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertEquals(
                R.string.hub_search_status_view_back_button_icon_description,
                mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
        assertEquals(Resources.ID_NULL, mModel.get(StatusProperties.STATUS_VIEW_TOOLTIP_TEXT));
        assertNull(mModel.get(StatusProperties.STATUS_VIEW_BACKGROUND));
        assertEquals(
                R.string.accessibility_toolbar_exit_hub_search,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testHubSearch_showsStatusViewAndClearsBackgroundAndTooltip() {
        mMediator.setStatusClickListener(ViewUtils.emptyClickListener());
        mMediator.setShowStatusView(false);

        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNotNull(mModel.get(StatusProperties.STATUS_VIEW_BACKGROUND));
        assertNotEquals(Resources.ID_NULL, mModel.get(StatusProperties.STATUS_VIEW_TOOLTIP_TEXT));

        doReturn(PageClassification.ANDROID_HUB)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.setOnStatusIconNavigateBackButtonPress(mOnClickListener);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertEquals(mOnClickListener, mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        assertNull(mModel.get(StatusProperties.STATUS_VIEW_BACKGROUND));
        assertEquals(Resources.ID_NULL, mModel.get(StatusProperties.STATUS_VIEW_TOOLTIP_TEXT));
    }

    @Test
    public void testStatusIcon_hubSearchWithPreviewMatchUrl() {
        doReturn(PageClassification.ANDROID_HUB)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertEquals(
                R.drawable.ic_arrow_back_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void testStatusIcon_tabSearchOverlayWithPreviewMatchUrl() {
        doReturn(PageClassification.ANDROID_TAB_SEARCH_OVERLAY)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertEquals(
                R.drawable.ic_arrow_back_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void testStatusIconOverride_hubSearch() {
        doReturn(PageClassification.ANDROID_HUB)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.setDefaultStatusIconOverrideResId(R.drawable.ic_suggestion_magnifier);

        assertEquals(
                R.drawable.ic_suggestion_magnifier,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
        assertEquals(0, mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        assertEquals(
                Resources.ID_NULL,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));
    }

    @Test
    public void testStatusIconOverride_tabSearchOverlay() {
        doReturn(PageClassification.ANDROID_TAB_SEARCH_OVERLAY)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.setDefaultStatusIconOverrideResId(R.drawable.ic_suggestion_magnifier);

        assertEquals(
                R.drawable.ic_suggestion_magnifier,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
        assertEquals(0, mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        assertEquals(
                Resources.ID_NULL,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));
    }

    @Test
    public void testWideIconTrue_hubSearch() {
        doReturn(PageClassification.ANDROID_HUB)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        mMediator.beginInput(mFuseboxSessionState);
        assertTrue(mModel.get(StatusProperties.USE_WIDE_STATUS_ICON));
    }

    @Test
    public void testWideIconTrue_tabSearchOverlay() {
        doReturn(PageClassification.ANDROID_TAB_SEARCH_OVERLAY)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        mMediator.beginInput(mFuseboxSessionState);
        assertTrue(mModel.get(StatusProperties.USE_WIDE_STATUS_ICON));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testSetTooltipText() {
        doReturn(PageClassification.NTP)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        mMediator.setStatusClickListener(null);
        mMediator.setBackground();
        // If there is no registered click listener, the tooltip text should be null.
        assertEquals(Resources.ID_NULL, mModel.get(StatusProperties.STATUS_VIEW_TOOLTIP_TEXT));

        mMediator.setStatusClickListener(ViewUtils.emptyClickListener());
        mMediator.setBackground();
        assertEquals(
                R.string.accessibility_menu_info,
                mModel.get(StatusProperties.STATUS_VIEW_TOOLTIP_TEXT));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM})
    public void testSetTooltipText_whenPageInfoMovedToAppMenu() {
        doReturn(PageClassification.NTP)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        mMediator.setBackground();
        assertEquals(Resources.ID_NULL, mModel.get(StatusProperties.STATUS_VIEW_TOOLTIP_TEXT));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testSetBackground() {
        doReturn(PageClassification.NTP)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        // When no click listener is set, background is null.
        mMediator.setBackground();
        assertNull(mModel.get(StatusProperties.STATUS_VIEW_BACKGROUND));

        // When a click listener is set, background is set.
        mModel.set(StatusProperties.STATUS_CLICK_LISTENER, ViewUtils.emptyClickListener());
        mMediator.setBackground();
        assertNotNull(mModel.get(StatusProperties.STATUS_VIEW_BACKGROUND));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM})
    public void testSetBackground_whenPageInfoMovedToAppMenu() {
        doReturn(PageClassification.NTP)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.WARNING,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);

        mMediator.setBackground();
        assertNull(mModel.get(StatusProperties.STATUS_VIEW_BACKGROUND));
    }

    @Test
    public void showStatusView_toggleVisibility() {
        mMediator.setShowStatusView(false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        mMediator.setShowStatusView(true);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
    }

    @Test
    @DisableFeatures({ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM})
    public void hideViewForSecureOrigins() {
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        mMediator.setShowStatusIconForSecureOrigins(false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));

        mMediator.updateSecurityIcon(
                R.drawable.ic_logo_googleg_20dp, /* tintList= */ 0, /* desc= */ 0);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.WARNING,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());

        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));

        mMediator.setShowStatusIconForSecureOrigins(true);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    @DisableFeatures({ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM})
    public void testShowStatusIconForSecureOrigins_restoresIconResourceAfterNavigation() {
        mMediator.updateSecurityIcon(
                R.drawable.ic_logo_googleg_20dp, /* tintList= */ 0, /* desc= */ 0);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());

        // Simulate Mini Origin Bar hiding status icon for secure origins.
        mMediator.setShowStatusIconForSecureOrigins(false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));

        // Simulate a navigation or URL update occurring while secure origin icon is hidden.
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));

        // Simulate Mini Origin Bar closing and restoring status icon for secure origins.
        mMediator.setShowStatusIconForSecureOrigins(true);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM})
    public void testUpdateStatusViewVisibility() {
        // Focused URL should always show the status view.
        mMediator.beginInput(mFuseboxSessionState);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        mMediator.endInput();
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        // Non-secure pages should show the status view.
        mMediator.updateSecurityIcon(
                R.drawable.ic_logo_googleg_20dp, /* tintList= */ 0, /* desc= */ 0);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.DANGEROUS,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        // Secure pages should not show the status view if the flag is off.
        mMediator.setShowStatusIconForSecureOrigins(false);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
    }

    @Test
    public void testUpdateStatusViewVisibility_withPermissionIcon() {
        mMediator.setShowStatusIconForSecureOrigins(false);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        PermissionIconResource icon = new PermissionIconResource(null, /* isIncognito= */ false);
        mMediator.showPermissionIcon(icon);

        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
    }

    @Test
    public void testUpdateStatusViewVisibility_withVerboseStatusText() {
        mMediator.setShowStatusIconForSecureOrigins(false);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ true,
                /* pageIsPaintPreview= */ false);

        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
    }

    @Test
    public void testUpdateStatusViewVisibility_withPaintPreview() {
        mMediator.setShowStatusIconForSecureOrigins(false);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        // Simulate Paint Preview active (third argument is true)
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ true);

        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM})
    public void setShowStatusIconForSecureOrigins_pageInfoMoved_phone() {
        // Set security level to SECURE, the status view should be hidden.
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        // Try to show the status icon, it should not work because the page info is moved to app
        // menu.
        mMediator.setShowStatusIconForSecureOrigins(true);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures({ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM})
    public void setShowStatusIconForSecureOrigins_pageInfoNotMoved_tablet() {
        // Tablet should not move page info to app menu, even if feature is enabled.

        // Set security level to SECURE, the status view should be shown initially.
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        assertTrue(mModel.get(StatusProperties.SHOW_STATUS_VIEW));

        // Try to hide the status icon, it should work because page info is not moved to app menu.
        mMediator.setShowStatusIconForSecureOrigins(false);
        assertFalse(mModel.get(StatusProperties.SHOW_STATUS_VIEW));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testStatusClickListener_showPageInfo() {
        mMediator.endInput();
        doReturn(true).when(mLocationBarDataProvider).hasTab();
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        doReturn(mWebContents).when(mTab).getWebContents();
        doReturn(JUnitTestGURLs.BLUE_1).when(mLocationBarDataProvider).getCurrentGurl();
        mMediator.updateSecurityIcon(R.drawable.ic_globe_24dp, /* tintList= */ 0, /* desc= */ 0);

        mModel.get(StatusProperties.STATUS_CLICK_LISTENER).onClick(null);
        verify(mPageInfoAction).show(any(), any());
    }

    @Test
    public void testStatusClickListener_withBackButtonPressListener() {
        doReturn(PageClassification.ANDROID_HUB)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.setOnStatusIconNavigateBackButtonPress(mOnClickListener);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        mModel.get(StatusProperties.STATUS_CLICK_LISTENER).onClick(null);
        verify(mOnClickListener).onClick(any());
    }

    @Test
    public void testStatusClickListener_withBackButtonPressListener_tabSearchOverlay() {
        doReturn(PageClassification.ANDROID_TAB_SEARCH_OVERLAY)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.setOnStatusIconNavigateBackButtonPress(mOnClickListener);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        mModel.get(StatusProperties.STATUS_CLICK_LISTENER).onClick(null);
        verify(mOnClickListener).onClick(any());
    }

    @Test
    public void testStatusClickListener_whenUrlHasFocus() {
        mMediator.beginInput(mFuseboxSessionState);
        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
    }

    @Test
    public void testFuseboxCompactMode_plusButton_allConditionsMet() {
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.beginInput(mFuseboxSessionState);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertEquals(
                StatusIconType.FUSEBOX_PLUS_BUTTON,
                mMediator.getStatusIconTypeSupplier().get().intValue());
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_add_round_20dp_with_inset,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());

        assertNotNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        mModel.get(StatusProperties.STATUS_CLICK_LISTENER).onClick(null);
        verify(mTogglePopupCallback).run();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM})
    public void testCallbackTriggeredWhenStatusViewHidden() {
        mMediator.setOnStatusViewHiddenForPageInfoRemoval(mOnStatusViewHiddenForPageInfoRemoval);

        mMediator.updateSecurityIcon(
                R.drawable.ic_logo_googleg_20dp, /* tintList= */ 0, /* desc= */ 0);
        mMediator.updateVerboseStatus(
                ConnectionSecurityLevel.SECURE,
                /* pageIsOffline= */ false,
                /* pageIsPaintPreview= */ false);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        verify(mOnStatusViewHiddenForPageInfoRemoval, times(3)).run();
    }

    @Test
    public void testFuseboxCompactMode_fallbackToSpark_notDesktop() {
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.beginInput(mFuseboxSessionState);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_add_round_20dp_with_inset,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void testFuseboxCompactMode_fallbackToSpark_notConventional() {
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.beginInput(mFuseboxSessionState);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.AI_MODE);
        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.search_spark_black_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void testFuseboxCompactMode_plusButton_disabledOnSuggestionsPopover() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        mFuseboxStateSupplier.set(FuseboxState.COMPACT);
        mMediator.beginInput(mFuseboxSessionState);
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mAutocompleteInput.setRequestType(AutocompleteRequestType.SEARCH);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotEquals(
                R.drawable.ic_add_round_20dp_with_inset,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void testStandby_focusedOnWebPage_showsSecurityIcon() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.updateSecurityIcon(R.drawable.ic_settings_tune_24dp, 0, 0);
        mMediator.beginInput(mFuseboxSessionState);

        assertFalse(mMediator.shouldDisplaySearchEngineIcon());

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_settings_tune_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void autocompleteStateChanged_updatesStatusIcon() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        mMediator.updateSecurityIcon(R.drawable.ic_settings_tune_24dp, 0, 0);
        mMediator.beginInput(mFuseboxSessionState);
        assertTrue(mMediator.shouldDisplaySearchEngineIcon());

        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        assertFalse(mMediator.shouldDisplaySearchEngineIcon());
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_settings_tune_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());

        mAutocompleteInput.setAutocompleteState(AutocompleteState.ENABLED);
        assertTrue(mMediator.shouldDisplaySearchEngineIcon());
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertNotEquals(
                R.drawable.ic_settings_tune_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void testDraftingNoFocus_searchQueryOnWebPage_showsSearchEngineIcon() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        mMediator.updateSecurityIcon(R.drawable.ic_settings_tune_24dp, 0, 0);
        mAutocompleteInput.setInitialUserText("en.wikipedia.org/wiki/Main_Page");
        mAutocompleteInput.setUserText("catseye");
        mMediator.beginInput(mFuseboxSessionState);

        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);

        assertTrue(mMediator.shouldDisplaySearchEngineIcon());
        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());
        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
    }

    @Test
    public void testDraftingNoFocus_clearedTextOnWebPage_showsSearchEngineIcon() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        mMediator.updateSecurityIcon(R.drawable.ic_settings_tune_24dp, 0, 0);
        mAutocompleteInput.setInitialUserText("en.wikipedia.org/wiki/Main_Page");
        mAutocompleteInput.setUserText("");
        mMediator.beginInput(mFuseboxSessionState);

        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);

        assertTrue(mMediator.shouldDisplaySearchEngineIcon());
        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());
        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testStandby_revertToInitialTextOnWebPage_showsSecurityIcon() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        mMediator.updateSecurityIcon(
                R.drawable.ic_settings_tune_24dp, 0, R.string.accessibility_menu_info);
        mAutocompleteInput.setInitialInput(
                "en.wikipedia.org/wiki/Main_Page", JUnitTestGURLs.BLUE_1);
        mAutocompleteInput.setUserText("catseye");
        mMediator.beginInput(mFuseboxSessionState);

        // Entering standby with drafted text (e.g. first Escape) retains search engine icon.
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING);
        assertTrue(mMediator.shouldDisplaySearchEngineIcon());
        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());

        // Reverting text back to initial URL while still in standby immediately restores the
        // security icon via the user-text observer without waiting for an async favicon callback.
        mAutocompleteInput.restoreInitialInput();
        assertFalse(mMediator.shouldDisplaySearchEngineIcon());
        assertEquals(R.drawable.ic_settings_tune_24dp, getModelIconID());
        assertNotNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        assertEquals(
                R.string.accessibility_menu_info,
                mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));

        // Async favicon arrival (or globe fallback) must not override the security icon.
        mMediator.onFaviconFetched(JUnitTestGURLs.BLUE_1, mMockFaviconDrawable);
        assertEquals(R.drawable.ic_settings_tune_24dp, getModelIconID());
        mMediator.onFaviconFetched(JUnitTestGURLs.BLUE_1, null);
        assertEquals(R.drawable.ic_settings_tune_24dp, getModelIconID());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testStandby_focusedWithInitialPreviewUrlOnWebPage_showsSecurityIcon() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        mMediator.updateSecurityIcon(
                R.drawable.ic_settings_tune_24dp, 0, R.string.accessibility_menu_info);
        mAutocompleteInput.setInitialInput(
                "en.wikipedia.org/wiki/Main_Page", JUnitTestGURLs.BLUE_1);
        mAutocompleteInput.setUserText("en.wikipedia.org/wiki/Main_Page");
        mAutocompleteInput.setPreviewMatchUrl(JUnitTestGURLs.BLUE_1);
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING);
        mMediator.beginInput(mFuseboxSessionState);

        mMediator.onFaviconFetched(JUnitTestGURLs.BLUE_1, mMockFaviconDrawable);
        assertFalse(mMediator.shouldDisplaySearchEngineIcon());
        assertEquals(R.drawable.ic_settings_tune_24dp, getModelIconID());
        assertNotNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        assertEquals(
                R.string.accessibility_menu_info,
                mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testSearchEngineIcon_clearsSecurityAccessibilityProperties() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        mMediator.updateSecurityIcon(
                R.drawable.ic_settings_tune_24dp, 0, R.string.accessibility_menu_info);
        assertEquals(
                R.string.accessibility_menu_info,
                mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
        assertEquals(
                R.string.accessibility_menu_info,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_TOAST_RES));
        assertEquals(
                R.string.accessibility_toolbar_view_site_info,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));
        assertNotNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));

        // Transitioning directly from SECURITY to SEARCH_ENGINE (e.g. tab switch back to a
        // DRAFTING_NO_FOCUS tab) must clear stale security accessibility properties.
        mAutocompleteInput.setInitialUserText("en.wikipedia.org/wiki/Main_Page");
        mAutocompleteInput.setUserText("catseye");
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        mMediator.beginInput(mFuseboxSessionState);

        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());
        assertEquals(Resources.ID_NULL, mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
        assertEquals(
                Resources.ID_NULL, mModel.get(StatusProperties.STATUS_ACCESSIBILITY_TOAST_RES));
        assertEquals(
                Resources.ID_NULL,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));
        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_PAGE_INFO_AS_APP_MENU_ITEM)
    public void testSearchEngineIcon_incognitoDraftingNoFocus_clearsSecurityAccessibility() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(true).when(mLocationBarDataProvider).isIncognitoBranded();
        mMediator.updateSecurityIcon(
                R.drawable.ic_settings_tune_24dp, 0, R.string.accessibility_menu_info);
        assertEquals(
                R.string.accessibility_menu_info,
                mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
        assertEquals(
                R.string.accessibility_menu_info,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_TOAST_RES));
        assertEquals(
                R.string.accessibility_toolbar_view_site_info,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));
        assertNotNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));

        mAutocompleteInput.setInitialUserText("en.wikipedia.org/wiki/Main_Page");
        mAutocompleteInput.setUserText("catseye");
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);
        mMediator.beginInput(mFuseboxSessionState);

        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());
        assertEquals(Resources.ID_NULL, mModel.get(StatusProperties.STATUS_ICON_DESCRIPTION_RES));
        assertEquals(
                Resources.ID_NULL, mModel.get(StatusProperties.STATUS_ACCESSIBILITY_TOAST_RES));
        assertEquals(
                Resources.ID_NULL,
                mModel.get(StatusProperties.STATUS_ACCESSIBILITY_DOUBLE_TAP_DESCRIPTION_RES));
        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
    }

    @Test
    public void testDraftingNoFocus_siteSearchOnWebPage_showsSearchEngineIcon() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        mMediator.updateSecurityIcon(R.drawable.ic_settings_tune_24dp, 0, 0);
        mAutocompleteInput.setSiteSearchData(new SiteSearchData("wiki", "Wikipedia"));
        mMediator.beginInput(mFuseboxSessionState);

        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mAutocompleteInput.setDisplayState(DisplayState.DRAFTING_NO_FOCUS);

        assertTrue(mMediator.shouldDisplaySearchEngineIcon());
        assertNotEquals(R.drawable.ic_settings_tune_24dp, getModelIconID());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_unfocused_allConditionsMet() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        ComposeplateUtils.setIsEnabledForTesting(true);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_add_round_20dp_with_inset,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_unfocused_disabledOnSuggestionsPopover() {
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.SUGGESTIONS_POPOVER);
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        ComposeplateUtils.setIsEnabledForTesting(true);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotEquals(
                R.drawable.ic_add_round_20dp_with_inset,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_unfocused_tablet() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        ComposeplateUtils.setIsEnabledForTesting(true);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        // Should fallback to Google logo or search logo on tablet NTP instead of plus button.
        if (mModel.get(StatusProperties.STATUS_ICON_RESOURCE) != null) {
            assertNotEquals(
                    R.drawable.ic_add_round_20dp_with_inset,
                    mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_unfocused_policyDisabled() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(false).when(mComposeboxBridgeJni).isFuseboxEligibleForProfile(any());

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        // When policy is disabled, it should fall back to search engine logo.
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_focused_fallsBackToGoogleLogo() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        ComposeplateUtils.setIsEnabledForTesting(true);

        // Focus the search box (begins input session).
        mMediator.beginInput(mFuseboxSessionState);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        // Should not be the plus button when focused, falls back to Google logo on NTP.
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_focusedStandbyNoFocus_showsPlusButton() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        ComposeplateUtils.setIsEnabledForTesting(true);

        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY_NO_FOCUS);

        mMediator.beginInput(mFuseboxSessionState);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_add_round_20dp_with_inset,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/false")
    public void testShowNtpPlusButton_unfocused_paramDisabled() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        ComposeplateUtils.setIsEnabledForTesting(true);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_unfocused_notNtp() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        ComposeplateUtils.setIsEnabledForTesting(true);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        // Should not be the plus button, fallback to secure icon or search icon.
        // On non-NTP page, we might show a globe or lock.
        if (mModel.get(StatusProperties.STATUS_ICON_RESOURCE) != null) {
            assertNotEquals(
                    R.drawable.ic_add_round_20dp_with_inset,
                    mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_hidden_whenPendingNavigationToWebPage() {
        // Setup: NTP is visible, and all conditions for plus button are met
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        ComposeplateUtils.setIsEnabledForTesting(true);

        // Verify it would show the plus button initially
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        assertEquals(
                R.drawable.ic_add_round_20dp_with_inset,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());

        // Setup: Mock a pending navigation to a non-NTP URL
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        doReturn(mWebContents).when(mTab).getWebContents();
        doReturn(mNavigationController).when(mWebContents).getNavigationController();
        doReturn(mNavigationEntry).when(mNavigationController).getPendingEntry();
        doReturn(JUnitTestGURLs.BLUE_1).when(mNavigationEntry).getUrl(); // Non-NTP URL

        // Trigger URL change (navigation start)
        mMediator.onUrlChanged();

        // Assert: Plus button is suppressed
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        StatusIconResource icon = mModel.get(StatusProperties.STATUS_ICON_RESOURCE);
        if (icon != null) {
            assertNotEquals(R.drawable.ic_add_round_20dp_with_inset, icon.getIconRes());
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_unfocused_isIncognito() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        ComposeplateUtils.setIsEnabledForTesting(true);

        // Incognito profile is OTR, which should disable composeplate / plus button.
        doReturn(true).when(mProfile).isOffTheRecord();

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        // In incognito NTP, no search engine logo is shown, status icon is null or fallback.
        // Just assert it is not the plus button.
        if (mModel.get(StatusProperties.STATUS_ICON_RESOURCE) != null) {
            assertNotEquals(
                    R.drawable.ic_add_round_20dp_with_inset,
                    mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
        }
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT + ":show_ntp_plus_button/true")
    public void testShowNtpPlusButton_unfocused_notGoogle() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(false).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        ComposeplateUtils.setIsEnabledForTesting(true);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        if (mModel.get(StatusProperties.STATUS_ICON_RESOURCE) != null) {
            assertNotEquals(
                    R.drawable.ic_add_round_20dp_with_inset,
                    mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
        }
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testShowNtpPlusButton_unfocused_featureDisabled() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        ComposeplateUtils.setIsEnabledForTesting(true);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        if (mModel.get(StatusProperties.STATUS_ICON_RESOURCE) != null) {
            assertNotEquals(
                    R.drawable.ic_add_round_20dp_with_inset,
                    mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
        }
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testSiteSearchDataChanged_omniboxIconUpdated() {
        mMediator.beginInput(mFuseboxSessionState);

        Shadows.shadowOf(Looper.getMainLooper()).idle();

        doReturn(mTemplateUrl).when(mTemplateUrlService).getTemplateUrlForKeyword("gemini");
        SiteSearchData geminiData = new SiteSearchData("gemini", "Gemini");
        mAutocompleteInput.setSiteSearchData(geminiData);

        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mSearchEngineService)
                .retrieveFavicon(eq(mTemplateUrl), mFaviconCallbackCaptor.capture());

        StatusIconResource geminiIcon = new StatusIconResource("gemini_icon", null, 0);
        mFaviconCallbackCaptor.getValue().onResult(geminiIcon);

        assertEquals("gemini_icon", getIconIdentifierForTesting());
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_MULTIMODAL_INPUT)
    public void testSiteSearchDataChanged_omniboxIconUpdated_withLatestSiteSearchData() {
        mMediator.beginInput(mFuseboxSessionState);

        Shadows.shadowOf(Looper.getMainLooper()).idle();

        // 1. User triggers @wiki first
        doReturn(mWikiTemplate).when(mTemplateUrlService).getTemplateUrlForKeyword("wiki");

        SiteSearchData wikiData = new SiteSearchData("wiki", "Wikipedia");
        mAutocompleteInput.setSiteSearchData(wikiData);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mSearchEngineService)
                .retrieveFavicon(eq(mWikiTemplate), mFaviconCallbackCaptor.capture());

        // 2. User changes suggestion from @wiki to @gemini
        doReturn(mGeminiTemplate).when(mTemplateUrlService).getTemplateUrlForKeyword("gemini");

        SiteSearchData geminiData = new SiteSearchData("gemini", "Gemini");
        mAutocompleteInput.setSiteSearchData(geminiData);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        // 3. Late callback returns @wiki icon
        StatusIconResource wikiResolvedIcon = new StatusIconResource("wiki_icon", null, 0);
        mFaviconCallbackCaptor.getValue().onResult(wikiResolvedIcon);

        // 4. Assert the late @wiki icon callback was safely discarded because active data is
        // @gemini
        assertNotEquals("wiki_icon", getIconIdentifierForTesting());
    }

    @Test
    public void testDestroy_duringActiveSession_unregistersInputObservers() {
        mMediator.beginInput(mFuseboxSessionState);

        assertTrue(mAutocompleteInput.getSiteSearchDataSupplier().hasObservers());
        assertTrue(mFulfillmentModeSupplier.hasObservers());
        assertTrue(mAutocompleteInput.getPreviewMatchUrlSupplier().hasObservers());
        assertTrue(mAutocompleteInput.getDisplayStateSupplier().hasObservers());
        assertTrue(mAutocompleteInput.getAutocompleteStateSupplier().hasObservers());
        assertTrue(mAutocompleteInput.getUserTextSupplier().hasObservers());

        mMediator.destroy();

        assertFalse(mAutocompleteInput.getSiteSearchDataSupplier().hasObservers());
        assertFalse(mFulfillmentModeSupplier.hasObservers());
        assertFalse(mAutocompleteInput.getPreviewMatchUrlSupplier().hasObservers());
        assertFalse(mAutocompleteInput.getDisplayStateSupplier().hasObservers());
        assertFalse(mAutocompleteInput.getAutocompleteStateSupplier().hasObservers());
        assertFalse(mAutocompleteInput.getUserTextSupplier().hasObservers());
    }

    @Test
    public void searchEngineLogo_hidden_whenPendingNavigationToWebPage() {
        // 1. Setup: NTP is visible initially
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        mMediator.beginInput(mFuseboxSessionState);
        mMediator.endInput();
        assertTrue(mMediator.shouldDisplaySearchEngineIcon());

        // 2. Setup: Mock a pending navigation to a non-NTP URL
        doReturn(mTab).when(mLocationBarDataProvider).getTab();
        doReturn(mWebContents).when(mTab).getWebContents();
        doReturn(mNavigationController).when(mWebContents).getNavigationController();
        doReturn(mNavigationEntry).when(mNavigationController).getPendingEntry();
        doReturn(JUnitTestGURLs.BLUE_1).when(mNavigationEntry).getUrl(); // Non-NTP URL

        // 3. Trigger URL change (navigation start)
        mMediator.onUrlChanged();

        // 4. Assert: Search engine logo is suppressed immediately
        assertFalse(mMediator.shouldDisplaySearchEngineIcon());

        // And it should fall back to the security icon (or null if none set).
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        StatusIconResource icon = mModel.get(StatusProperties.STATUS_ICON_RESOURCE);
        if (icon != null) {
            assertNotEquals(R.drawable.ic_logo_googleg_20dp, icon.getIconRes());
        }
    }

    @Test
    public void searchEngineLogo_shownInInputSession_whenPendingNavigationToWebPage() {
        doReturn(JUnitTestGURLs.BLUE_1).when(mNavigationEntry).getUrl();
        doReturn(mNavigationEntry).when(mNavigationController).getPendingEntry();

        mMediator.beginInput(mFuseboxSessionState);

        assertEquals(
                StatusIconType.SEARCH_ENGINE,
                mMediator.getStatusIconTypeSupplier().get().intValue());
    }

    @Test
    public void testHover_enabledWhenClickListenerSet() {
        doReturn(PageClassification.ANDROID_HUB)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        mMediator.setOnStatusIconNavigateBackButtonPress(mOnClickListener);
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);

        assertNotNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        assertTrue(mModel.get(StatusProperties.STATUS_VIEW_HOVER_ENABLED));
    }

    @Test
    public void testHover_disabledWhenClickListenerNull() {
        mMediator.beginInput(mFuseboxSessionState);

        assertNull(mModel.get(StatusProperties.STATUS_CLICK_LISTENER));
        assertFalse(mModel.get(StatusProperties.STATUS_VIEW_HOVER_ENABLED));
    }

    @Test
    public void statusIcon_searchEngineIconShownWhenPendingNavigationToNtp() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(JUnitTestGURLs.NTP_URL).when(mNavigationEntry).getUrl();
        doReturn(mNavigationEntry).when(mNavigationController).getPendingEntry();
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void displayStateChanged_updatesStatusIcon() {
        mAutocompleteInput.setAutocompleteState(AutocompleteState.STANDBY);
        mMediator.updateSecurityIcon(R.drawable.ic_settings_tune_24dp, 0, 0);
        mMediator.beginInput(mFuseboxSessionState);
        assertEquals(
                R.drawable.ic_settings_tune_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());

        mAutocompleteInput.setDisplayState(DisplayState.SUGGESTIONS);
        assertNotNull(mModel.get(StatusProperties.STATUS_ICON_RESOURCE));
        assertEquals(
                R.drawable.ic_settings_tune_24dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void statusIcon_searchEngineIconShownWhenPendingNavigationToEmptyUrl() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(GURL.emptyGURL()).when(mNavigationEntry).getUrl();
        doReturn(mNavigationEntry).when(mNavigationController).getPendingEntry();
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void statusIcon_searchEngineIconShownWhenNewWindowUrlIsEmpty() {
        doReturn(false).when(mNewTabPageDelegate).isCurrentlyVisible();
        doReturn(GURL.emptyGURL()).when(mLocationBarDataProvider).getCurrentGurl();
        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        assertEquals(
                R.drawable.ic_logo_googleg_20dp,
                mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconRes());
    }

    @Test
    public void statusIconCornerRadius_default() {
        mMediator.beginInput(mFuseboxSessionState);
        assertEquals(
                R.dimen.omnibox_small_icon_rounding_radius,
                mModel.get(StatusProperties.STATUS_ICON_CORNER_RADIUS));

        mMediator.endInput();
        assertEquals(
                R.dimen.omnibox_search_engine_logo_composed_half_size,
                mModel.get(StatusProperties.STATUS_ICON_CORNER_RADIUS));
    }

    @Test
    public void statusIconCornerRadius_desktop() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);

        mMediator.beginInput(mFuseboxSessionState);
        mMediator.endInput();
        assertEquals(
                R.dimen.omnibox_search_engine_logo_composed_half_size_desktop,
                mModel.get(StatusProperties.STATUS_ICON_CORNER_RADIUS));
    }

    @Test
    public void updateLocationBarIcon_queriesPageClassificationAndPendingEntryAtMostOnce() {
        doReturn(true).when(mNewTabPageDelegate).isCurrentlyVisible();
        mFuseboxLayoutModeSupplier.set(FuseboxLayoutMode.TOOLBAR);
        clearInvocations(mLocationBarDataProvider, mNavigationController);

        mMediator.updateLocationBarIcon(IconTransitionType.CROSSFADE);
        verify(mLocationBarDataProvider).getPageClassification(false);
        verify(mNavigationController, atMostOnce()).getPendingEntry();

        clearInvocations(mLocationBarDataProvider, mNavigationController);
        mMediator.onUrlChanged();
        verify(mLocationBarDataProvider, times(2)).getPageClassification(false);
        verify(mNavigationController, atMostOnce()).getPendingEntry();
    }

    @Test
    public void aimSpark_desktop_srpFulfillment_ignoresAimRequestType() {
        // An AI Mode request type alone used to show the spark.
        mAutocompleteInput.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        beginDesktopInput(FulfillmentMode.SRP);

        assertEquals(
                StatusIconType.SEARCH_ENGINE,
                mMediator.getStatusIconTypeSupplier().get().intValue());
        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());
    }

    @Test
    public void aimSpark_desktop_aimFulfillment_showsSpark() {
        beginDesktopInput(FulfillmentMode.AIM);

        assertEquals(
                StatusIconType.AIM_SPARK, mMediator.getStatusIconTypeSupplier().get().intValue());
        assertEquals(R.drawable.search_spark_black_24dp, getModelIconID());
    }

    @Test
    public void aimSpark_notDesktop_aimFulfillment_showsSearchEngineIcon() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);
        mMediator.beginInput(mFuseboxSessionState);

        assertEquals(
                StatusIconType.SEARCH_ENGINE,
                mMediator.getStatusIconTypeSupplier().get().intValue());
    }

    @Test
    public void aimSpark_desktop_fulfillmentModeFlipsMidSession_crossfadesIcon() {
        beginDesktopInput(FulfillmentMode.SRP);
        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());

        mFulfillmentModeSupplier.set(FulfillmentMode.AIM);
        StatusIconResource icon = mModel.get(StatusProperties.STATUS_ICON_RESOURCE);
        assertEquals(R.drawable.search_spark_black_24dp, icon.getIconRes());
        assertEquals(IconTransitionType.CROSSFADE, icon.getTransitionType());

        mFulfillmentModeSupplier.set(FulfillmentMode.SRP);
        assertEquals(R.drawable.ic_logo_googleg_20dp, getModelIconID());
    }

    @Test
    public void aimSpark_desktop_endInput_unregistersFulfillmentModeObserver() {
        beginDesktopInput(FulfillmentMode.AIM);
        assertTrue(mFulfillmentModeSupplier.hasObservers());

        mMediator.endInput();

        assertFalse(mFulfillmentModeSupplier.hasObservers());
        assertEquals(StatusIconType.NONE, mMediator.getStatusIconTypeSupplier().get().intValue());
    }

    private void setDisplayState(@DisplayState int state) {
        mAutocompleteInput.setDisplayState(state);
        mMediator.beginInput(mFuseboxSessionState);
    }

    private String getIconIdentifierForTesting() {
        return mModel.get(StatusProperties.STATUS_ICON_RESOURCE).getIconIdentifierForTesting();
    }

    private void beginDesktopInput(@FulfillmentMode int fulfillmentMode) {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        mFulfillmentModeSupplier.set(fulfillmentMode);
        mMediator.beginInput(mFuseboxSessionState);
    }
}
