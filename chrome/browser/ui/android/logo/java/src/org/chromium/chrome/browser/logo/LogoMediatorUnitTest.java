// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.logo;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.APP_LAUNCH_SEARCH_ENGINE_HAD_LOGO;

import android.content.Context;
import android.graphics.drawable.Drawable;

import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniUniquePtr;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.homepage.HomepageManager;
import org.chromium.chrome.browser.logo.LogoBridge.Logo;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.ColorUtils;

/** Unit tests for the {@link LogoMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class LogoMediatorUnitTest {

    private static final String TEST_ANIMATED_LOGO_URL = "http://animated-logo.com";
    private static final String TEST_DARK_ANIMATED_LOGO_URL = "http://dark-animated-logo.com";
    private static final String TEST_CLICK_URL = "http://click-url.com";
    private static final String TEST_LOG_URL = "http://log-url.com";
    private static final String TEST_LOG_URL_NETWORK = "http://log-url-network.com";
    private static final String TEST_DARK_LOG_URL = "http://dark-log.com";
    private static final String TEST_CTA_LOG_URL = "http://cta-log.com";
    private static final String TEST_DARK_CTA_LOG_URL = "http://dark-cta-log.com";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Profile mProfile;

    @Mock LogoBridge.Natives mLogoBridgeJniMock;

    @Mock LogoBridge mLogoBridge;

    @Mock TemplateUrlService mTemplateUrlService;

    @Mock TemplateUrl mTemplateUrl;

    @Mock Callback<LoadUrlParams> mLogoClickedCallback;

    @Mock Callback<Logo> mOnLogoAvailableCallback;

    @Mock DoodleCache mDoodleCache;

    @Captor
    private ArgumentCaptor<TemplateUrlService.TemplateUrlServiceObserver>
            mTemplateUrlServiceObserverArgumentCaptor;

    @Captor private ArgumentCaptor<LogoBridge.LogoObserver> mLogoObserverArgumentCaptor;

    private Context mContext;
    private PropertyModel mLogoModel;

    @Before
    public void setUp() {
        mContext = ApplicationProvider.getApplicationContext();

        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(true);
        when(mTemplateUrlService.doesDefaultSearchEngineHaveLogo()).thenReturn(true);
        when(mTemplateUrlService.getDefaultSearchEngineTemplateUrl()).thenReturn(mTemplateUrl);
        when(mTemplateUrl.getKeyword()).thenReturn(null);

        DoodleCache.setInstanceForTesting(mDoodleCache);
        LogoBridgeJni.setInstanceForTesting(mLogoBridgeJniMock);

        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mProfile.getBaseName()).thenReturn(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        ThreadUtils.runOnUiThreadBlocking(
                () -> HomepageManager.getForProfile(mProfile).setJavaPrefHomepageEnabled(true));

        mLogoModel = new PropertyModel(LogoProperties.ALL_KEYS);
    }

    @After
    public void tearDown() {
        DoodleCache.setInstanceForTesting(null);
    }

    @Test
    public void testDseChangedAndGoogleIsDseAndDoodleIsSupported() {
        LogoMediator logoMediator = createMediator(mContext.getDrawable(R.drawable.ic_google_logo));
        Assert.assertNotNull(logoMediator.getDefaultGoogleLogoDrawable());

        verify(mTemplateUrlService)
                .addObserver(mTemplateUrlServiceObserverArgumentCaptor.capture());
        mTemplateUrlServiceObserverArgumentCaptor.getValue().onTemplateURLServiceChanged();

        verify(mLogoBridge, times(1)).getCurrentLogo(any());
    }

    @Test
    public void testDseChangedAndGoogleIsNotDse() {
        LogoMediator logoMediator = createMediator(mContext.getDrawable(R.drawable.ic_google_logo));
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);
        Assert.assertNull(logoMediator.getDefaultGoogleLogoDrawable());

        verify(mTemplateUrlService)
                .addObserver(mTemplateUrlServiceObserverArgumentCaptor.capture());
        mTemplateUrlServiceObserverArgumentCaptor.getValue().onTemplateURLServiceChanged();

        verify(mLogoBridge, times(1)).getCurrentLogo(any());
    }

    @Test
    public void testDseChangedAndDoesNotHaveLogo() {
        createMediator();
        when(mTemplateUrlService.doesDefaultSearchEngineHaveLogo()).thenReturn(false);

        verify(mTemplateUrlService)
                .addObserver(mTemplateUrlServiceObserverArgumentCaptor.capture());
        mTemplateUrlServiceObserverArgumentCaptor.getValue().onTemplateURLServiceChanged();

        verify(mLogoBridge, times(0)).getCurrentLogo(any());
    }

    @Test
    public void testLoadLogoWhenLogoNotLoaded() {
        LogoMediator logoMediator = createMediator();
        logoMediator.setHasLogoLoadedForCurrentSearchEngineForTesting(false);
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);

        logoMediator.updateVisibility(/* animationEnabled= */ false);

        verify(mLogoBridge, times(1)).getCurrentLogo(any());
    }

    @Test
    public void testLoadLogoUpdatesCache() {
        LogoMediator logoMediator = createMediator();
        logoMediator.setHasLogoLoadedForCurrentSearchEngineForTesting(false);
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);
        Logo logo =
                new Logo(
                        /* image= */ null,
                        /* darkImage= */ null,
                        /* onClickUrl= */ null,
                        /* altText= */ null,
                        /* animatedLogoUrl= */ null,
                        /* darkAnimatedLogoUrl= */ null,
                        TEST_LOG_URL_NETWORK,
                        /* darkLogUrl= */ null,
                        /* ctaLogUrl= */ null,
                        /* darkCtaLogUrl= */ null);

        logoMediator.updateVisibility(/* animationEnabled= */ false);

        verify(mLogoBridge).getCurrentLogo(mLogoObserverArgumentCaptor.capture());
        mLogoObserverArgumentCaptor.getValue().onLogoAvailable(logo, false);

        verify(mDoodleCache).updateCachedDoodle(logo, null);
        verify(mLogoBridge).recordImpression(eq(TEST_LOG_URL_NETWORK), any());
    }

    @Test
    public void testLoadLogoFromCache() {
        LogoMediator logoMediator = createMediator();
        logoMediator.setHasLogoLoadedForCurrentSearchEngineForTesting(false);
        Logo cachedLogo =
                new Logo(
                        /* image= */ null,
                        /* darkImage= */ null,
                        TEST_CLICK_URL,
                        /* altText= */ null,
                        /* animatedLogoUrl= */ null,
                        /* darkAnimatedLogoUrl= */ null,
                        TEST_LOG_URL,
                        /* darkLogUrl= */ null,
                        /* ctaLogUrl= */ null,
                        /* darkCtaLogUrl= */ null);
        when(mDoodleCache.getCachedDoodle(any())).thenReturn(cachedLogo);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("NewTabPage.LogoShown", 0)
                        .expectIntRecord("NewTabPage.LogoShown.FromCache", 0)
                        .build();

        logoMediator.updateVisibility(/* animationEnabled= */ true);

        histogramWatcher.assertExpected();

        // Should use cached logo and not call bridge
        verify(mLogoBridge, never()).getCurrentLogo(any());
        assertEquals(cachedLogo, mLogoModel.get(LogoProperties.LOGO));
        // Animation should be disabled when loading from cache
        Assert.assertFalse(mLogoModel.get(LogoProperties.ANIMATION_ENABLED));
        verify(mLogoBridge).recordImpression(eq(TEST_LOG_URL), any());
    }

    @Test
    public void testLoadAnimatedLogoFromCache() {
        LogoMediator logoMediator = createMediator();
        logoMediator.setHasLogoLoadedForCurrentSearchEngineForTesting(false);
        Logo cachedLogo =
                new Logo(
                        /* image= */ null,
                        /* darkImage= */ null,
                        /* onClickUrl= */ TEST_CLICK_URL,
                        /* altText= */ null,
                        /* animatedLogoUrl= */ TEST_ANIMATED_LOGO_URL,
                        /* darkAnimatedLogoUrl= */ null,
                        TEST_LOG_URL,
                        /* darkLogUrl= */ null,
                        /* ctaLogUrl= */ null,
                        /* darkCtaLogUrl= */ null);
        when(mDoodleCache.getCachedDoodle(any())).thenReturn(cachedLogo);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("NewTabPage.LogoShown", 1)
                        .expectIntRecord("NewTabPage.LogoShown.FromCache", 1)
                        .build();

        logoMediator.updateVisibility(/* animationEnabled= */ true);

        histogramWatcher.assertExpected();

        // Should use cached logo and not call bridge
        verify(mLogoBridge, never()).getCurrentLogo(any());
        assertEquals(cachedLogo, mLogoModel.get(LogoProperties.LOGO));
        // Animation should be disabled when loading from cache
        Assert.assertFalse(mLogoModel.get(LogoProperties.ANIMATION_ENABLED));
        verify(mLogoBridge).recordImpression(eq(TEST_LOG_URL), any());
    }

    @Test
    public void testLoadAnimatedLogoFromCache_DarkMode() {
        ColorUtils.setInNightModeForTesting(true);
        try {
            LogoMediator logoMediator = createMediator();
            logoMediator.setHasLogoLoadedForCurrentSearchEngineForTesting(false);
            Logo cachedLogo =
                    new Logo(
                            /* image= */ null,
                            /* darkImage= */ null,
                            TEST_CLICK_URL,
                            /* altText= */ null,
                            TEST_ANIMATED_LOGO_URL,
                            TEST_DARK_ANIMATED_LOGO_URL,
                            /* logUrl= */ null,
                            /* darkLogUrl= */ null,
                            /* ctaLogUrl= */ null,
                            /* darkCtaLogUrl= */ null);
            when(mDoodleCache.getCachedDoodle(any())).thenReturn(cachedLogo);

            logoMediator.updateVisibility(/* animationEnabled= */ true);

            assertEquals(TEST_DARK_ANIMATED_LOGO_URL, logoMediator.getAnimatedLogoUrlForTesting());
        } finally {
            ColorUtils.setInNightModeForTesting(null);
        }
    }

    @Test
    public void testLoadLogoWhenLogoHasLoaded() {
        LogoMediator logoMediator = createMediator();
        logoMediator.setHasLogoLoadedForCurrentSearchEngineForTesting(true);
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);

        logoMediator.updateVisibility(/* animationEnabled= */ false);

        verify(mLogoBridge, times(0)).getCurrentLogo(any());
    }

    @Test
    public void testInitWithNativeWhenParentSurfaceIsVisible() {
        LogoMediator logoMediator = createMediatorWithoutNative();
        logoMediator.updateVisibility(/* animationEnabled= */ false);

        assertTrue(logoMediator.isLogoVisible());
        // When parent surface is shown while native library isn't loaded, calling
        // updateVisibilityAndMaybeCleanUp() will add a pending load task.
        assertTrue(logoMediator.getIsLoadPendingForTesting());
        logoMediator.initWithNative(mProfile);

        assertTrue(logoMediator.isLogoVisible());
        verify(mLogoBridge, times(1)).getCurrentLogo(any());
        verify(mTemplateUrlService).addObserver(logoMediator);
    }

    @SuppressWarnings("DirectInvocationOnMock")
    @Test
    public void testInitWithoutNativeWhenDseDoesNotHaveLogo() {
        LogoMediator logoMediator = createMediatorWithoutNative();
        boolean originKeyValue =
                ChromeSharedPreferences.getInstance()
                        .readBoolean(
                                APP_LAUNCH_SEARCH_ENGINE_HAD_LOGO,
                                mTemplateUrlService.doesDefaultSearchEngineHaveLogo());
        ChromeSharedPreferences.getInstance()
                .writeBoolean(APP_LAUNCH_SEARCH_ENGINE_HAD_LOGO, false);
        logoMediator.updateVisibility(/* animationEnabled= */ false);
        Assert.assertFalse(mLogoModel.get(LogoProperties.VISIBILITY));
        Assert.assertFalse(logoMediator.getIsLoadPendingForTesting());
        verify(mLogoBridge, times(0)).destroy();
        ChromeSharedPreferences.getInstance()
                .writeBoolean(APP_LAUNCH_SEARCH_ENGINE_HAD_LOGO, originKeyValue);
    }

    @Test
    public void testUpdateVisibility() {
        LogoMediator logoMediator = createMediator();

        // If parent surface is shown, logo should be loaded and bridge shouldn't be
        // destroyed.
        logoMediator.setLogoBridgeForTesting(mLogoBridge);
        logoMediator.updateVisibility(/* animationEnabled= */ false);
        assertTrue(logoMediator.isLogoVisible());
        verify(mLogoBridge).getCurrentLogo(any());
        verify(mLogoBridge, never()).destroy();
        Assert.assertFalse(mLogoModel.get(LogoProperties.ANIMATION_ENABLED));

        // Attached the test for animationEnabled.
        logoMediator.setHasLogoLoadedForCurrentSearchEngineForTesting(false);
        logoMediator.updateVisibility(/* animationEnabled= */ true);
        assertTrue(mLogoModel.get(LogoProperties.ANIMATION_ENABLED));
    }

    @Test
    public void testDestroyWhenInitWithNative() {
        LogoMediator logoMediator = createMediator();
        logoMediator.setLogoBridgeForTesting(null);
        logoMediator.destroy();
        verify(mTemplateUrlService).removeObserver(logoMediator);
    }

    @Test
    public void testIsDefaultGoogleLogoShown() {
        LogoMediator logoMediator = createMediator();

        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(true);
        verify(mTemplateUrlService)
                .addObserver(mTemplateUrlServiceObserverArgumentCaptor.capture());
        mTemplateUrlServiceObserverArgumentCaptor.getValue().onTemplateURLServiceChanged();

        logoMediator.setShouldShowLogoForTesting(true);
        mLogoModel.set(LogoProperties.VISIBILITY, true);
        assertTrue(logoMediator.isDefaultGoogleLogoShown());

        Logo logo = mock(Logo.class);
        mLogoModel.set(LogoProperties.LOGO, logo);
        Assert.assertFalse(logoMediator.isDefaultGoogleLogoShown());

        mLogoModel.set(LogoProperties.LOGO, null);
        assertTrue(logoMediator.isDefaultGoogleLogoShown());

        logoMediator.setShouldShowLogoForTesting(false);
        Assert.assertFalse(logoMediator.isDefaultGoogleLogoShown());

        logoMediator.setShouldShowLogoForTesting(true);
        mLogoModel.set(LogoProperties.VISIBILITY, false);
        Assert.assertFalse(logoMediator.isDefaultGoogleLogoShown());

        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);
        mTemplateUrlServiceObserverArgumentCaptor.getValue().onTemplateURLServiceChanged();
        logoMediator.setShouldShowLogoForTesting(true);
        mLogoModel.set(LogoProperties.VISIBILITY, true);
        Assert.assertFalse(logoMediator.isDefaultGoogleLogoShown());
    }

    @Test
    public void testUpdateDefaultGoogleLogo_NoDoodle() {
        LogoMediator logoMediator = createMediator();
        Drawable drawable = mock(Drawable.class);
        logoMediator.updateDefaultGoogleLogo(drawable);

        assertEquals(drawable, logoMediator.getDefaultGoogleLogoDrawable());
        assertTrue(mLogoModel.get(LogoProperties.SHOW_DEFAULT_GOOGLE_LOGO));
    }

    @Test
    public void testUpdateDefaultGoogleLogo_WithDoodle() {
        LogoMediator logoMediator = createMediator();
        Logo logo = mock(Logo.class);
        mLogoModel.set(LogoProperties.LOGO, logo);

        Drawable drawable = mock(Drawable.class);
        Assert.assertThrows(
                AssertionError.class, () -> logoMediator.updateDefaultGoogleLogo(drawable));
    }

    @Test
    public void testOnLogoClicked_AfterDestroy() {
        LogoMediator logoMediator = createMediator();
        logoMediator.destroy();

        logoMediator.onLogoClicked(false);

        verify(mLogoClickedCallback, never()).onResult(any());
    }

    @Test
    public void testOnLogoClicked_LazyImageFetcher() {
        LogoMediator logoMediator = createMediator();
        Assert.assertNull(logoMediator.getImageFetcherForTesting());

        logoMediator.setAnimatedLogoUrlForTesting(TEST_ANIMATED_LOGO_URL);

        logoMediator.onLogoClicked(false);

        Assert.assertNotNull(logoMediator.getImageFetcherForTesting());
    }

    @Test
    public void testOnLogoClicked_StaticLogo_OpensUrl() {
        LogoMediator logoMediator = createMediator();
        logoMediator.setOnLogoClickUrlForTesting(TEST_CLICK_URL);

        logoMediator.onLogoClicked(false);

        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mLogoClickedCallback).onResult(captor.capture());
        assertEquals(TEST_CLICK_URL, captor.getValue().getUrl());
    }

    private LogoMediator createMediator() {
        return createMediator(null);
    }

    private LogoMediator createMediator(@Nullable Drawable defaultGoogleLogoDrawable) {
        LogoMediator logoMediator = createMediatorWithoutNative(defaultGoogleLogoDrawable);
        logoMediator.initWithNative(mProfile);
        return logoMediator;
    }

    private LogoMediator createMediatorWithoutNative() {
        return createMediatorWithoutNative(null);
    }

    private LogoMediator createMediatorWithoutNative(@Nullable Drawable defaultGoogleLogoDrawable) {
        LogoMediator logoMediator =
                new LogoMediator(
                        mContext,
                        mLogoClickedCallback,
                        mLogoModel,
                        mOnLogoAvailableCallback,
                        null,
                        defaultGoogleLogoDrawable);
        logoMediator.setLogoBridgeForTesting(mLogoBridge);
        return logoMediator;
    }

    @Test
    public void testDuplicatePingsAreSuppressed() {
        LogoMediator logoMediator = createMediator();
        logoMediator.setHasLogoLoadedForCurrentSearchEngineForTesting(false);
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);

        logoMediator.updateVisibility(false);

        verify(mLogoBridge).getCurrentLogo(mLogoObserverArgumentCaptor.capture());

        Logo cachedLogo =
                new Logo(
                        /* image= */ null,
                        /* darkImage= */ null,
                        TEST_CLICK_URL,
                        /* altText= */ null,
                        /* animatedLogoUrl= */ null,
                        /* darkAnimatedLogoUrl= */ null,
                        TEST_LOG_URL,
                        /* darkLogUrl= */ null,
                        /* ctaLogUrl= */ null,
                        /* darkCtaLogUrl= */ null);
        Logo freshLogo =
                new Logo(
                        /* image= */ null,
                        /* darkImage= */ null,
                        TEST_CLICK_URL,
                        /* altText= */ null,
                        /* animatedLogoUrl= */ null,
                        /* darkAnimatedLogoUrl= */ null,
                        TEST_LOG_URL,
                        /* darkLogUrl= */ null,
                        /* ctaLogUrl= */ null,
                        /* darkCtaLogUrl= */ null);

        mLogoObserverArgumentCaptor.getValue().onLogoAvailable(cachedLogo, true);
        mLogoObserverArgumentCaptor.getValue().onLogoAvailable(freshLogo, false);

        // Should only record impression once
        verify(mLogoBridge).recordImpression(eq(TEST_LOG_URL), any());
    }

    @Test
    public void testGetImpressionLogUrl_LightMode() {
        LogoMediator logoMediator = createMediator();
        Logo logo =
                new Logo(
                        /* image= */ null,
                        /* darkImage= */ null,
                        /* onClickUrl= */ null,
                        /* altText= */ null,
                        /* animatedLogoUrl= */ null,
                        /* darkAnimatedLogoUrl= */ null,
                        TEST_LOG_URL,
                        TEST_DARK_LOG_URL,
                        TEST_CTA_LOG_URL,
                        TEST_DARK_CTA_LOG_URL);

        // Light mode prioritizes ctaLogUrl over logUrl
        assertEquals(TEST_CTA_LOG_URL, logoMediator.getImpressionLogUrl(logo));

        // Falls back to logUrl if ctaLogUrl is null
        Logo logoNoCta =
                new Logo(
                        /* image= */ null,
                        /* darkImage= */ null,
                        /* onClickUrl= */ null,
                        /* altText= */ null,
                        /* animatedLogoUrl= */ null,
                        /* darkAnimatedLogoUrl= */ null,
                        TEST_LOG_URL,
                        TEST_DARK_LOG_URL,
                        /* ctaLogUrl= */ null,
                        TEST_DARK_CTA_LOG_URL);
        assertEquals(TEST_LOG_URL, logoMediator.getImpressionLogUrl(logoNoCta));
    }

    @Test
    public void testGetImpressionLogUrl_NightMode() {
        ColorUtils.setInNightModeForTesting(true);
        try {
            LogoMediator logoMediator = createMediator();
            Logo logo =
                    new Logo(
                            /* image= */ null,
                            /* darkImage= */ null,
                            /* onClickUrl= */ null,
                            /* altText= */ null,
                            /* animatedLogoUrl= */ null,
                            /* darkAnimatedLogoUrl= */ null,
                            TEST_LOG_URL,
                            TEST_DARK_LOG_URL,
                            TEST_CTA_LOG_URL,
                            TEST_DARK_CTA_LOG_URL);

            // Night mode prioritizes darkCtaLogUrl
            assertEquals(TEST_DARK_CTA_LOG_URL, logoMediator.getImpressionLogUrl(logo));

            // Falls back to darkLogUrl if darkCtaLogUrl is null
            Logo logoNoDarkCta =
                    new Logo(
                            /* image= */ null,
                            /* darkImage= */ null,
                            /* onClickUrl= */ null,
                            /* altText= */ null,
                            /* animatedLogoUrl= */ null,
                            /* darkAnimatedLogoUrl= */ null,
                            TEST_LOG_URL,
                            TEST_DARK_LOG_URL,
                            TEST_CTA_LOG_URL,
                            /* darkCtaLogUrl= */ null);
            assertEquals(TEST_DARK_LOG_URL, logoMediator.getImpressionLogUrl(logoNoDarkCta));

            // Falls back to darkLogUrl if both CTA log URLs are null
            Logo logoStaticDark =
                    new Logo(
                            /* image= */ null,
                            /* darkImage= */ null,
                            /* onClickUrl= */ null,
                            /* altText= */ null,
                            /* animatedLogoUrl= */ null,
                            /* darkAnimatedLogoUrl= */ null,
                            TEST_LOG_URL,
                            TEST_DARK_LOG_URL,
                            /* ctaLogUrl= */ null,
                            /* darkCtaLogUrl= */ null);
            assertEquals(TEST_DARK_LOG_URL, logoMediator.getImpressionLogUrl(logoStaticDark));

            // Falls back to ctaLogUrl if no dark log URLs are present
            Logo logoNoDark =
                    new Logo(
                            /* image= */ null,
                            /* darkImage= */ null,
                            /* onClickUrl= */ null,
                            /* altText= */ null,
                            /* animatedLogoUrl= */ null,
                            /* darkAnimatedLogoUrl= */ null,
                            TEST_LOG_URL,
                            /* darkLogUrl= */ null,
                            TEST_CTA_LOG_URL,
                            /* darkCtaLogUrl= */ null);
            assertEquals(TEST_CTA_LOG_URL, logoMediator.getImpressionLogUrl(logoNoDark));

            // Falls back to logUrl if no dark log URLs and no ctaLogUrl are present
            Logo logoOnlyLog =
                    new Logo(
                            /* image= */ null,
                            /* darkImage= */ null,
                            /* onClickUrl= */ null,
                            /* altText= */ null,
                            /* animatedLogoUrl= */ null,
                            /* darkAnimatedLogoUrl= */ null,
                            TEST_LOG_URL,
                            /* darkLogUrl= */ null,
                            /* ctaLogUrl= */ null,
                            /* darkCtaLogUrl= */ null);
            assertEquals(TEST_LOG_URL, logoMediator.getImpressionLogUrl(logoOnlyLog));
        } finally {
            ColorUtils.setInNightModeForTesting(null);
        }
    }

    @Test
    public void testGetImpressionLogUrl_NullLogo() {
        LogoMediator logoMediator = createMediator();
        Assert.assertNull(logoMediator.getImpressionLogUrl(null));
    }

    @Test
    public void testSwitchBetweenGoogleAndCachedThirdPartyLogo() {
        Drawable defaultGoogleLogoDrawable = mock(Drawable.class);
        LogoMediator logoMediator = createMediator(defaultGoogleLogoDrawable);
        verify(mTemplateUrlService)
                .addObserver(mTemplateUrlServiceObserverArgumentCaptor.capture());

        Logo bingLogo = mock(Logo.class);
        when(mDoodleCache.getCachedDoodle("bing.com")).thenReturn(bingLogo);
        when(mDoodleCache.getCachedDoodle("google.com")).thenReturn(null);

        // 1. Switch from Google to Bing.
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);
        when(mTemplateUrl.getKeyword()).thenReturn("bing.com");
        mTemplateUrlServiceObserverArgumentCaptor.getValue().onTemplateURLServiceChanged();
        assertEquals(bingLogo, mLogoModel.get(LogoProperties.LOGO));

        // 2. Switch from Bing to Google (no doodle).
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(true);
        when(mTemplateUrl.getKeyword()).thenReturn("google.com");
        mTemplateUrlServiceObserverArgumentCaptor.getValue().onTemplateURLServiceChanged();
        Assert.assertNull(mLogoModel.get(LogoProperties.LOGO));
        assertEquals(
                defaultGoogleLogoDrawable,
                mLogoModel.get(LogoProperties.DEFAULT_GOOGLE_LOGO_DRAWABLE));

        // 3. Switch from Google to Bing again (Cache Hit).
        when(mTemplateUrlService.isDefaultSearchEngineGoogle()).thenReturn(false);
        when(mTemplateUrl.getKeyword()).thenReturn("bing.com");
        mTemplateUrlServiceObserverArgumentCaptor.getValue().onTemplateURLServiceChanged();
        assertEquals(bingLogo, mLogoModel.get(LogoProperties.LOGO));
    }

    @Test
    public void testLogoBridgeLifecycle() {
        JniUniquePtr<LogoBridge.NativeLogoBridge> nativePtr = JniUniquePtr.createForTesting(1L);
        when(mLogoBridgeJniMock.init(mProfile)).thenReturn(nativePtr);

        LogoBridge logoBridge = new LogoBridge(mProfile);
        LogoMediator logoMediator = createMediatorWithoutNative();
        logoMediator.setLogoBridgeForTesting(logoBridge);
        logoMediator.initWithNative(mProfile);
        logoMediator.updateVisibility(/* animationEnabled= */ false);

        verify(mLogoBridgeJniMock).init(mProfile);
        verify(mLogoBridgeJniMock)
                .getCurrentLogo(eq(nativePtr), mLogoObserverArgumentCaptor.capture());

        Logo logo =
                new Logo(
                        /* image= */ null,
                        /* darkImage= */ null,
                        /* onClickUrl= */ null,
                        /* altText= */ null,
                        /* animatedLogoUrl= */ null,
                        /* darkAnimatedLogoUrl= */ null,
                        TEST_LOG_URL,
                        /* darkLogUrl= */ null,
                        /* ctaLogUrl= */ null,
                        /* darkCtaLogUrl= */ null);
        mLogoObserverArgumentCaptor.getValue().onLogoAvailable(logo, /* fromCache= */ true);
        verify(mLogoBridgeJniMock).recordImpression(eq(nativePtr), eq(TEST_LOG_URL), any());

        logoMediator.destroy();
    }
}
