// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNotNull;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.robolectric.Shadows.shadowOf;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Bitmap;

import androidx.annotation.DrawableRes;

import org.jni_zero.JniUniquePtr;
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
import org.robolectric.shadow.api.Shadow;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.locale.LocaleManager;
import org.chromium.chrome.browser.locale.LocaleManagerDelegate;
import org.chromium.chrome.browser.omnibox.SearchEngineService.NativeSearchEngineServiceAndroid;
import org.chromium.chrome.browser.omnibox.SearchEngineService.SearchEngineIconObserver;
import org.chromium.chrome.browser.omnibox.SearchEngineService.SearchEngineNameObserver;
import org.chromium.chrome.browser.omnibox.status.StatusProperties.StatusIconResource;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.SearchEngineType;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.search_engines.settings.SearchEngineIconUtils;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper.FaviconImageCallback;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeaturesClass;
import org.chromium.components.search_engines.AiModeButtonUiConfig;
import org.chromium.components.search_engines.SearchEngineAssets;
import org.chromium.components.search_engines.SearchEngineAssets.SearchEngineIcon;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.url.GURL;

import java.io.ByteArrayOutputStream;

/** Unit tests for {@link SearchEngineService}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SearchEngineServiceUnitTest {
    private static final String LOGO_URL = "https://www.search.com/";
    private static final String TEMPLATE_URL = "https://www.search.com/search?q={query}";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Captor private ArgumentCaptor<FaviconImageCallback> mCallbackCaptor;
    @Captor private ArgumentCaptor<Callback<Bitmap>> mImageFetcherCallbackCaptor;
    @Captor private ArgumentCaptor<StatusIconResource> mStatusIconCaptor;
    @Mock private FaviconHelper mFaviconHelper;
    @Mock private ImageFetcher mImageFetcher;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private TemplateUrl mTemplateUrl;
    @Mock private Callback<StatusIconResource> mStarterPackCallback;
    @Mock private LocaleManagerDelegate mLocaleManagerDelegate;
    @Mock private Profile mProfile;
    @Mock private SearchEngineNameObserver mHintTextObserver;
    @Mock private SearchEngineIconObserver mEngineIconObserver;
    @Mock private SearchEngineService.Natives mSearchEngineServiceNatives;
    @Mock private JniUniquePtr<NativeSearchEngineServiceAndroid> mNativeSearchEngineServiceAndroid;

    private Context mContext;
    private Bitmap mBitmap;
    private SearchEngineAssets mSearchEngineAssets;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        mBitmap = Shadow.newInstanceOf(Bitmap.class);
        shadowOf(mBitmap).appendDescription("test");
        mSearchEngineAssets =
                new SearchEngineAssets(
                        SearchEngineIconUtils.createFaviconFetcher(mProfile, mFaviconHelper),
                        /* useStarterPackVectorIcons= */ true);

        lenient().doReturn(true).when(mProfile).isNativeInitialized();
        SearchEngineServiceJni.setInstanceForTesting(mSearchEngineServiceNatives);
        lenient()
                .doReturn(mNativeSearchEngineServiceAndroid)
                .when(mSearchEngineServiceNatives)
                .init(any(), any());
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        lenient().doReturn("keyword").when(mTemplateUrl).getKeyword();
        lenient().doReturn(TEMPLATE_URL).when(mTemplateUrl).getURL();
        lenient().doReturn(new GURL(LOGO_URL)).when(mTemplateUrl).getFaviconURL();
        lenient()
                .doReturn(mTemplateUrl)
                .when(mTemplateUrlService)
                .getDefaultSearchEngineTemplateUrl();
        lenient().doReturn(false).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        lenient()
                .doReturn(SearchEngineType.SEARCH_ENGINE_OTHER)
                .when(mTemplateUrlService)
                .getSearchEngineTypeFromTemplateUrl(any());
        lenient().doReturn(false).when(mLocaleManagerDelegate).needToCheckForSearchEnginePromo();
        LocaleManager.getInstance().setDelegateForTest(mLocaleManagerDelegate);

        lenient()
                .doReturn(true)
                .when(mFaviconHelper)
                .getLocalFaviconImageForURL(
                        any(), any(), anyInt(), anyBoolean(), mCallbackCaptor.capture());
    }

    @Test
    public void testDefaultEnabledBehavior() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addSearchEngineNameObserver(mHintTextObserver);

        // Show DSE logo when using regular profile.
        doReturn(false).when(mProfile).isOffTheRecord();
        searchEngineService = new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        assertTrue(searchEngineService.shouldShowSearchEngineLogo());

        // Suppress DSE logo when using incognito profile.
        doReturn(true).when(mProfile).isOffTheRecord();
        searchEngineService = new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        assertFalse(searchEngineService.shouldShowSearchEngineLogo());

        // Verify observer notified.
        verify(mHintTextObserver).onSearchEngineNameChanged();
    }

    @Test
    public void getSearchEngineLogo() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);
        verify(mEngineIconObserver).onSearchEngineIconChanged(null);
        clearInvocations(mEngineIconObserver);

        // SearchEngineService retrieves logo when it's first created, and whenever the DSE changes.
        verify(mFaviconHelper)
                .getLocalFaviconImageForURL(
                        eq(mProfile), eq(new GURL(LOGO_URL)), anyInt(), eq(true), any());
        mCallbackCaptor.getValue().onFaviconAvailable(mBitmap, new GURL(LOGO_URL));

        verify(mEngineIconObserver).onSearchEngineIconChanged(isNotNull());
    }

    @Test
    public void getSearchEngineLogo_nullTemplateUrlService() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);

        verify(mEngineIconObserver).onSearchEngineIconChanged(null);
    }

    @Test
    public void getSearchEngineLogo_searchEngineGoogle() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);
        verify(mEngineIconObserver).onSearchEngineIconChanged(null);
        clearInvocations(mEngineIconObserver);

        // Simulate DSE change to Google.
        doReturn(SearchEngineType.SEARCH_ENGINE_GOOGLE)
                .when(mTemplateUrlService)
                .getSearchEngineTypeFromTemplateUrl(any());
        searchEngineService.onTemplateURLServiceChanged();

        verify(mEngineIconObserver).onSearchEngineIconChanged(mStatusIconCaptor.capture());
        assertEquals(
                new StatusIconResource(R.drawable.ic_logo_googleg_20dp, Resources.ID_NULL),
                mStatusIconCaptor.getValue());
        assertEquals(R.drawable.ic_logo_googleg_20dp, mStatusIconCaptor.getValue().getIconRes());
    }

    private void configureSearchEngine(String keyword, String shortName) {
        doReturn(
                        "google".equals(keyword)
                                ? SearchEngineType.SEARCH_ENGINE_GOOGLE
                                : SearchEngineType.SEARCH_ENGINE_OTHER)
                .when(mTemplateUrlService)
                .getSearchEngineTypeFromTemplateUrl(any());
        doReturn(keyword).when(mTemplateUrl).getKeyword();
        doReturn(shortName).when(mTemplateUrl).getShortName();
    }

    @Test
    public void onTemplateUrlServiceChanged_newTemplateUrl_withSamePreviousEngine() {
        {
            // Google to Google
            configureSearchEngine("google", "Google");
            var searchEngineService =
                    new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
            searchEngineService.addSearchEngineNameObserver(mHintTextObserver);

            // Verify observer notified.
            verify(mHintTextObserver).onSearchEngineNameChanged();
            clearInvocations(mHintTextObserver);

            // Make an update
            configureSearchEngine("google", "Google");
            searchEngineService.onTemplateURLServiceChanged();

            // Verify observer not notified if engine name didn't change.
            verify(mHintTextObserver, never()).onSearchEngineNameChanged();
        }

        clearInvocations(mHintTextObserver);

        {
            // Non-Google to same non-Google.
            configureSearchEngine("engine", "Some Engine");
            var searchEngineService =
                    new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
            searchEngineService.addSearchEngineNameObserver(mHintTextObserver);
            clearInvocations(mHintTextObserver);

            // Make an update
            configureSearchEngine("engine", "Another Engine");
            searchEngineService.onTemplateURLServiceChanged();

            // Verify observer notified of name change.
            verify(mHintTextObserver).onSearchEngineNameChanged();
        }

        clearInvocations(mHintTextObserver);

        {
            // Non-Google, unnamed engine
            configureSearchEngine("engine", "Some Engine");
            var searchEngineService =
                    new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
            searchEngineService.addSearchEngineNameObserver(mHintTextObserver);
            clearInvocations(mHintTextObserver);

            // Make an update
            configureSearchEngine("engine", null);
            searchEngineService.onTemplateURLServiceChanged();

            // Verify observer notified.
            verify(mHintTextObserver).onSearchEngineNameChanged();
        }

        clearInvocations(mHintTextObserver);

        {
            // Non-Google, unnamed engine
            configureSearchEngine("engine", "Some Engine");
            var searchEngineService =
                    new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
            searchEngineService.addSearchEngineNameObserver(mHintTextObserver);
            clearInvocations(mHintTextObserver);

            // Make an update to no engine
            doReturn(null).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();
            searchEngineService.onTemplateURLServiceChanged();

            // Verify observer notified.
            verify(mHintTextObserver).onSearchEngineNameChanged();
        }
    }

    @Test
    public void getSearchEngineLogo_faviconCached() {
        // Expect only one actual fetch, that happens independently from get request.
        // All get requests always supply cached value.
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);
        verify(mEngineIconObserver).onSearchEngineIconChanged(null);
        clearInvocations(mEngineIconObserver);

        verify(mFaviconHelper)
                .getLocalFaviconImageForURL(
                        eq(mProfile), eq(new GURL(LOGO_URL)), anyInt(), eq(true), any());
        mCallbackCaptor.getValue().onFaviconAvailable(mBitmap, new GURL(LOGO_URL));

        verify(mEngineIconObserver).onSearchEngineIconChanged(isNotNull());
    }

    @Test
    public void getSearchEngineLogo_nullUrl() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);

        // Simulate DSE change - policy blocking searches
        doReturn(null).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();
        searchEngineService.onTemplateURLServiceChanged();

        verify(mEngineIconObserver).onSearchEngineIconChanged(null);
    }

    @Test
    public void getSearchEngineLogo_faviconHelperError() {
        // Simulate FaviconHelper failure on the next TemplateUrl change.
        doReturn(false)
                .when(mFaviconHelper)
                .getLocalFaviconImageForURL(any(), any(), anyInt(), anyBoolean(), any());
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);

        verify(mEngineIconObserver).onSearchEngineIconChanged(null);
    }

    @Test
    public void getSearchEngineLogo_returnedBitmapNull() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);

        verify(mEngineIconObserver).onSearchEngineIconChanged(null);
        clearInvocations(mEngineIconObserver);

        verify(mFaviconHelper)
                .getLocalFaviconImageForURL(
                        eq(mProfile),
                        eq(new GURL(LOGO_URL)),
                        anyInt(),
                        eq(true),
                        mCallbackCaptor.capture());
        FaviconImageCallback faviconCallback = mCallbackCaptor.getValue();
        faviconCallback.onFaviconAvailable(null, new GURL(LOGO_URL));

        // Not emitting second null icon
        verifyNoMoreInteractions(mEngineIconObserver);
    }

    @Test
    public void needToCheckForSearchEnginePromo_SecurityExceptionThrown() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        doThrow(SecurityException.class)
                .when(mLocaleManagerDelegate)
                .needToCheckForSearchEnginePromo();

        try {
            searchEngineService.needToCheckForSearchEnginePromo();
        } catch (Exception e) {
            throw new AssertionError("No exception should be thrown.", e);
        }
    }

    @Test
    public void needToCheckForSearchEnginePromo_DeadObjectRuntimeExceptionThrown() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        doThrow(RuntimeException.class)
                .when(mLocaleManagerDelegate)
                .needToCheckForSearchEnginePromo();

        try {
            searchEngineService.needToCheckForSearchEnginePromo();
        } catch (Exception e) {
            throw new AssertionError("No exception should be thrown.", e);
        }
    }

    @Test
    public void needToCheckForSearchEnginePromo_resultCached() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        doThrow(RuntimeException.class)
                .when(mLocaleManagerDelegate)
                .needToCheckForSearchEnginePromo();
        assertFalse(searchEngineService.needToCheckForSearchEnginePromo());

        clearInvocations(mLocaleManagerDelegate);

        doReturn(true).when(mLocaleManagerDelegate).needToCheckForSearchEnginePromo();

        assertTrue(searchEngineService.needToCheckForSearchEnginePromo());

        clearInvocations(mLocaleManagerDelegate);

        doReturn(false).when(mLocaleManagerDelegate).needToCheckForSearchEnginePromo();

        assertFalse(searchEngineService.needToCheckForSearchEnginePromo());
        assertFalse(searchEngineService.needToCheckForSearchEnginePromo());
        assertFalse(searchEngineService.needToCheckForSearchEnginePromo());

        verify(mLocaleManagerDelegate).needToCheckForSearchEnginePromo();
    }

    @Test
    public void testIsDefaultSearchEngineGoogle() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);

        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        assertTrue(searchEngineService.isDefaultSearchEngineGoogle());

        doReturn(false).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        assertFalse(searchEngineService.isDefaultSearchEngineGoogle());
    }

    @Test
    public void testRetrieveFavicon_Gemini() {
        checkStarterPackFavicon(StarterPackId.GEMINI, R.drawable.ic_spark_24dp);
    }

    @Test
    public void testRetrieveFavicon_Bookmarks() {
        checkStarterPackFavicon(StarterPackId.BOOKMARKS, R.drawable.ic_star_24dp);
    }

    @Test
    public void testRetrieveFavicon_History() {
        checkStarterPackFavicon(StarterPackId.HISTORY, R.drawable.ic_history_24dp);
    }

    @Test
    public void testRetrieveFavicon_Tabs() {
        checkStarterPackFavicon(StarterPackId.TABS, R.drawable.switch_to_tab);
    }

    @Test
    public void testRetrieveFavicon_AiMode() {
        checkStarterPackFavicon(StarterPackId.AI_MODE, R.drawable.search_spark);
    }

    private void checkStarterPackFavicon(
            @StarterPackId int starterPackId, int expectedDrawableRes) {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        doReturn(starterPackId).when(mTemplateUrl).getStarterPackId();

        searchEngineService.retrieveFavicon(mTemplateUrl, mStarterPackCallback);

        verify(mStarterPackCallback).onResult(mStatusIconCaptor.capture());
        assertEquals(
                new StatusIconResource(
                        SearchEngineIcon.fromDrawableRes(
                                expectedDrawableRes, /* isMonochrome= */ true),
                        R.color.default_icon_color_accent1_tint_list),
                mStatusIconCaptor.getValue());
    }

    @Test
    public void testGetNtpHintText_UseShortAskHint_onDesktop() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        configureSearchEngine("google", "Google");
        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);

        assertEquals("Ask Google", searchEngineService.getNtpHintText(mContext));
    }

    @Test
    public void testGetNtpHintText_Default_onMobile() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        configureSearchEngine("google", "Google");
        OmniboxFeaturesClass.UseAskHintForNtp.setValueForTesting(false);
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);

        assertEquals("Search Google or type URL", searchEngineService.getNtpHintText(mContext));
    }

    @Test
    public void testGetNtpHintText_UseLongAskHint_onMobile() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        configureSearchEngine("google", "Google");
        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        OmniboxFeaturesClass.UseAskHintForNtp.setValueForTesting(true);
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);

        assertEquals("Ask Google or type URL", searchEngineService.getNtpHintText(mContext));
    }

    @Test
    public void testGetNtpHintText_UseEmptyHint() {
        configureSearchEngine("engine", "");
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);

        assertEquals("Search or type URL", searchEngineService.getNtpHintText(mContext));
    }

    @Test
    public void testGetOmniboxHintStringRes_Default() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        configureSearchEngine("google", "Google");
        OmniboxFeaturesClass.UseAskHintForNtp.setValueForTesting(false);
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        assertEquals(
                R.string.omnibox_empty_hint_with_dse_name,
                searchEngineService.getOmniboxHintStringRes());
    }

    @Test
    public void testGetOmniboxHintStringRes_AskHint() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        configureSearchEngine("google", "Google");
        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        OmniboxFeaturesClass.UseAskHintForNtp.setValueForTesting(true);
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        assertEquals(
                R.string.omnibox_empty_ask_hint_with_dse_name,
                searchEngineService.getOmniboxHintStringRes());
    }

    @Test
    public void testGetOmniboxHintStringRes_onDesktop() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(true);
        configureSearchEngine("google", "Google");
        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        assertEquals(
                R.string.omnibox_empty_ask_hint_with_dse_name,
                searchEngineService.getOmniboxHintStringRes());
    }

    @Test
    public void testGetOmniboxHintStringRes_NonGoogle() {
        configureSearchEngine("yahoo", "Yahoo");
        OmniboxFeaturesClass.UseAskHintForNtp.setValueForTesting(true);
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        assertEquals(
                R.string.omnibox_empty_hint_with_dse_name,
                searchEngineService.getOmniboxHintStringRes());
    }

    private static AiModeButtonUiConfig createTestAiModeButtonUiConfig(GURL faviconUrl) {
        return new AiModeButtonUiConfig(
                "AI Mode",
                "Ask AI Mode",
                "AI Mode button",
                "Always show AI Mode",
                "Ask AI Mode",
                faviconUrl,
                "",
                GURL.emptyGURL());
    }

    @Test
    public void getAiModeButtonUiConfigSupplier_initialState() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);

        assertNull(searchEngineService.getAiModeButtonUiConfigSupplier().get());
        assertEquals(
                new StatusIconResource(R.drawable.ic_search_spark_24dp, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());
        verify(mSearchEngineServiceNatives).init(searchEngineService, mProfile);
    }

    @Test
    public void onAiModeButtonUiConfigChanged_updatesSupplier() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        assertNull(searchEngineService.getAiModeButtonUiConfigSupplier().get());

        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        var config = createTestAiModeButtonUiConfig(GURL.emptyGURL());
        searchEngineService.onAiModeButtonUiConfigChanged(config);
        assertSame(config, searchEngineService.getAiModeButtonUiConfigSupplier().get());
        assertEquals(
                new StatusIconResource(R.drawable.ic_search_spark_24dp, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());

        searchEngineService.onAiModeButtonUiConfigChanged(null);
        assertNull(searchEngineService.getAiModeButtonUiConfigSupplier().get());
    }

    @Test
    public void onAiModeButtonUiConfigChanged_retrievesFaviconAndIgnoresDuplicateConfig() {
        OmniboxCapabilities.setIsDesktopPlatformForTesting(false);
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        var faviconUrl = new GURL(LOGO_URL);
        var config = createTestAiModeButtonUiConfig(faviconUrl);

        // A third party engine shows the loupe until its icon is fetched.
        searchEngineService.onAiModeButtonUiConfigChanged(config);
        assertEquals(
                new StatusIconResource(R.drawable.ic_search_24dp, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());

        int iconSizePx =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.omnibox_search_engine_logo_composed_size);
        var expectedParams =
                ImageFetcher.Params.create(
                        faviconUrl,
                        ImageFetcher.OMNIBOX_UMA_CLIENT_NAME,
                        SearchEngineService.TRAFFIC_ANNOTATION,
                        iconSizePx,
                        iconSizePx);
        verify(mImageFetcher).fetchImage(eq(expectedParams), mImageFetcherCallbackCaptor.capture());
        mImageFetcherCallbackCaptor.getValue().onResult(mBitmap);
        assertEquals(
                new StatusIconResource(LOGO_URL, mBitmap, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());

        // Replacing with a new instance carrying identical data should not reset icon or refetch.
        clearInvocations(mImageFetcher);
        searchEngineService.onAiModeButtonUiConfigChanged(
                createTestAiModeButtonUiConfig(faviconUrl));
        assertEquals(
                new StatusIconResource(LOGO_URL, mBitmap, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());
        verify(mImageFetcher, never()).fetchImage(any(), any());
    }

    @Test
    public void onAiModeButtonUiConfigChanged_keepsLoupeOnNullBitmapAndResetsWhenReplaced() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.onAiModeButtonUiConfigChanged(
                createTestAiModeButtonUiConfig(new GURL(LOGO_URL)));
        verify(mImageFetcher).fetchImage(any(), mImageFetcherCallbackCaptor.capture());

        // Null bitmap from ImageFetcher must leave the fallback loupe icon intact.
        mImageFetcherCallbackCaptor.getValue().onResult(null);
        assertEquals(
                new StatusIconResource(R.drawable.ic_search_24dp, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());

        // Valid bitmap updates the supplier, and replacing the config with Google's resets it
        // back to the spark icon.
        mImageFetcherCallbackCaptor.getValue().onResult(mBitmap);
        assertEquals(
                new StatusIconResource(LOGO_URL, mBitmap, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());

        doReturn(true).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        searchEngineService.onAiModeButtonUiConfigChanged(
                createTestAiModeButtonUiConfig(GURL.emptyGURL()));
        assertEquals(
                new StatusIconResource(R.drawable.ic_search_spark_24dp, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());
    }

    @Test
    public void onAiModeButtonUiConfigChanged_ignoresIconOfReplacedConfig_ThirdParty() {
        testIgnoresIconOfReplacedConfigImpl(
                /* isReplacementGoogle= */ false, R.drawable.ic_search_24dp);
    }

    @Test
    public void onAiModeButtonUiConfigChanged_ignoresIconOfReplacedConfig_Google() {
        testIgnoresIconOfReplacedConfigImpl(
                /* isReplacementGoogle= */ true, R.drawable.ic_search_spark_24dp);
    }

    @Test
    public void destroy_destroysNativePeer() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.destroy();

        verify(mNativeSearchEngineServiceAndroid).destroy();
        verify(mFaviconHelper).destroy();
        verify(mImageFetcher).destroy();
    }

    /**
     * Verifies that a late icon of a replaced third party config doesn't replace the icon of the
     * new config.
     *
     * @param isReplacementGoogle Whether the new config is Google's.
     * @param expectedIconRes The icon expected for the new config.
     */
    private void testIgnoresIconOfReplacedConfigImpl(
            boolean isReplacementGoogle, @DrawableRes int expectedIconRes) {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.onAiModeButtonUiConfigChanged(
                createTestAiModeButtonUiConfig(new GURL(LOGO_URL)));
        verify(mImageFetcher).fetchImage(any(), mImageFetcherCallbackCaptor.capture());
        Callback<Bitmap> replacedConfigCallback = mImageFetcherCallbackCaptor.getValue();

        doReturn(isReplacementGoogle).when(mTemplateUrlService).isDefaultSearchEngineGoogle();
        searchEngineService.onAiModeButtonUiConfigChanged(
                createTestAiModeButtonUiConfig(
                        isReplacementGoogle
                                ? GURL.emptyGURL()
                                : new GURL("https://www.other.com/")));
        replacedConfigCallback.onResult(mBitmap);

        assertEquals(
                new StatusIconResource(expectedIconRes, 0),
                searchEngineService.getAiModeButtonIconSupplier().get());
    }

    @Test
    public void onTemplateUrlServiceChanged_unchangedDseSkipsFaviconRetrieval() {
        SearchEngineAssets.setIsChromeBrandedForTesting(true);
        doReturn(createTestPngBytes()).when(mTemplateUrl).getBuiltInSearchEngineIconPngBytes();
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        RobolectricUtil.runAllBackgroundAndUi();
        searchEngineService.addIconObserver(mEngineIconObserver);
        clearInvocations(mTemplateUrl, mFaviconHelper, mEngineIconObserver);

        searchEngineService.onTemplateURLServiceChanged();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mTemplateUrl, never()).getBuiltInSearchEngineIconPngBytes();
        verify(mFaviconHelper, never())
                .getLocalFaviconImageForURL(any(), any(), anyInt(), anyBoolean(), any());
        verify(mEngineIconObserver, never()).onSearchEngineIconChanged(any());
    }

    @Test
    public void retrieveFavicon_brandedBuiltInIconDecodedOffUiThreadAndCached() {
        SearchEngineAssets.setIsChromeBrandedForTesting(true);
        doReturn(createTestPngBytes()).when(mTemplateUrl).getBuiltInSearchEngineIconPngBytes();
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);
        verify(mEngineIconObserver).onSearchEngineIconChanged(null);

        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngineIconObserver).onSearchEngineIconChanged(isNotNull());

        clearInvocations(mTemplateUrl);
        searchEngineService.retrieveFavicon(mTemplateUrl, mStarterPackCallback);
        verify(mTemplateUrl, never()).getBuiltInSearchEngineIconPngBytes();
        verify(mStarterPackCallback).onResult(isNotNull());
    }

    @Test
    public void onTemplateUrlServiceChanged_discardsStaleAsyncBrandedIcon() {
        SearchEngineAssets.setIsChromeBrandedForTesting(true);
        doReturn(createTestPngBytes()).when(mTemplateUrl).getBuiltInSearchEngineIconPngBytes();
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        searchEngineService.addIconObserver(mEngineIconObserver);
        clearInvocations(mEngineIconObserver);

        configureSearchEngine("google", "Google");
        doReturn(null).when(mTemplateUrl).getBuiltInSearchEngineIconPngBytes();
        searchEngineService.onTemplateURLServiceChanged();
        verify(mEngineIconObserver)
                .onSearchEngineIconChanged(
                        new StatusIconResource(R.drawable.ic_logo_googleg_20dp, Resources.ID_NULL));

        clearInvocations(mEngineIconObserver);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mEngineIconObserver, never()).onSearchEngineIconChanged(any());
    }

    @Test
    public void onTemplateUrlServiceChanged_retriesWhenFaviconMissing() {
        var searchEngineService =
                new SearchEngineService(mProfile, mSearchEngineAssets, mImageFetcher);
        verify(mFaviconHelper)
                .getLocalFaviconImageForURL(
                        eq(mProfile), eq(new GURL(LOGO_URL)), anyInt(), eq(true), any());
        mCallbackCaptor.getValue().onFaviconAvailable(null, new GURL(LOGO_URL));

        clearInvocations(mFaviconHelper);
        searchEngineService.onTemplateURLServiceChanged();
        verify(mFaviconHelper)
                .getLocalFaviconImageForURL(
                        eq(mProfile), eq(new GURL(LOGO_URL)), anyInt(), eq(true), any());
        mCallbackCaptor.getValue().onFaviconAvailable(mBitmap, new GURL(LOGO_URL));

        clearInvocations(mFaviconHelper);
        searchEngineService.onTemplateURLServiceChanged();
        verify(mFaviconHelper, never())
                .getLocalFaviconImageForURL(any(), any(), anyInt(), anyBoolean(), any());
    }

    private static byte[] createTestPngBytes() {
        Bitmap bitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        bitmap.compress(Bitmap.CompressFormat.PNG, 100, out);
        return out.toByteArray();
    }
}
