// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.search_engines.settings.common;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.withSettings;

import android.content.Context;
import android.graphics.Bitmap;
import android.view.ContextThemeWrapper;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.AimEligibilityServiceFactory;
import org.chromium.chrome.browser.search_engines.AimEligibilityServiceFactoryJni;
import org.chromium.chrome.browser.search_engines.R;
import org.chromium.chrome.browser.search_engines.SearchEngineType;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper.FaviconImageCallback;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridge.GoogleFaviconServerCallback;
import org.chromium.components.favicon.LargeIconBridge.LargeIconCallback;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.search_engines.SearchEngineAssets;
import org.chromium.components.search_engines.SearchEngineAssets.SearchEngineIcon;
import org.chromium.components.search_engines.SearchEngineSettingsDataProvider;
import org.chromium.components.search_engines.StarterPackId;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.listmenu.ListMenuDelegate;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.List;

/** Unit tests for {@link BaseSiteSearchMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BaseSiteSearchMediatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private TemplateUrlService mTemplateUrlService;
    @Mock private FaviconHelper.Natives mFaviconHelperJni;
    @Mock private LargeIconBridge.Natives mLargeIconBridgeJni;
    @Mock private TemplateUrl mTemplateUrl;
    @Mock private ListMenuDelegate mMenuDelegate;
    @Mock private AimEligibilityServiceFactory.Natives mAimEligibilityNativesMock;
    @Mock private UserPrefs.Natives mUserPrefsJniMock;
    @Mock private PrefService mPrefServiceMock;
    @Mock private SearchEngineSettingsDataProvider mSettingsDataProvider;

    @Captor private ArgumentCaptor<FaviconImageCallback> mFaviconCallbackCaptor;
    @Captor private ArgumentCaptor<GoogleFaviconServerCallback> mServerCallbackCaptor;
    @Captor private ArgumentCaptor<LargeIconCallback> mLargeIconCallbackCaptor;

    private Context mContext;
    private ModelList mModelList;
    private BaseSiteSearchMediator mMediator;

    @Before
    public void setUp() {
        UserPrefsJni.setInstanceForTesting(mUserPrefsJniMock);
        doReturn(mPrefServiceMock).when(mUserPrefsJniMock).get(any(Profile.class));

        AimEligibilityServiceFactoryJni.setInstanceForTesting(mAimEligibilityNativesMock);
        doReturn(true).when(mAimEligibilityNativesMock).isAimStarterPackEnabled(mProfile);

        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);

        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        doReturn(1L).when(mFaviconHelperJni).init();
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeJni);
        lenient().doReturn(1L).when(mLargeIconBridgeJni).init();

        // Stub defaults needed by real SearchEngineAssets on both branded and unbranded builds.
        lenient().doReturn(GURL.emptyGURL()).when(mTemplateUrl).getFaviconURL();
        lenient().doReturn("example.com").when(mTemplateUrl).getKeyword();
        lenient().doReturn(StarterPackId.NONE).when(mTemplateUrl).getStarterPackId();
        lenient()
                .doReturn(SearchEngineType.SEARCH_ENGINE_OTHER)
                .when(mTemplateUrlService)
                .getSearchEngineTypeFromTemplateUrl(any());

        mModelList = new ModelList();

        mMediator =
                mock(
                        BaseSiteSearchMediator.class,
                        withSettings()
                                .useConstructor(
                                        mContext, mModelList, mProfile, mSettingsDataProvider)
                                .defaultAnswer(Mockito.CALLS_REAL_METHODS));
    }

    @After
    public void tearDown() {
        if (mMediator != null) {
            mMediator.destroy();
        }
    }

    @Test
    public void testInitializeTemplateUrlService() {
        mMediator.initializeTemplateUrlService();

        verify(mTemplateUrlService).addObserver(mMediator);

        ArgumentCaptor<Runnable> runnableCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mTemplateUrlService).runWhenLoaded(runnableCaptor.capture());

        runnableCaptor.getValue().run();
        verify(mMediator).refreshList();
    }

    @Test
    public void testDestroy() {
        BaseSiteSearchMediator mediator = mMediator;
        mMediator = null;
        mediator.destroy();

        verify(mTemplateUrlService).removeObserver(mediator);
        verify(mFaviconHelperJni).destroy(1L);
        // The provider is owned by the settings fragment and shared with the other sections, so
        // the mediator must leave it open.
        verify(mSettingsDataProvider, never()).close();
    }

    @Test
    public void testOnTemplateURLServiceChanged() {
        mMediator.onTemplateURLServiceChanged();

        verify(mMediator).refreshList();
    }

    @Test
    public void testCreateListItem() {
        doReturn("SearchSite").when(mTemplateUrl).getShortName();
        doReturn("site.com").when(mTemplateUrl).getKeyword();
        doReturn(mMenuDelegate).when(mMediator).createMenuDelegate(mTemplateUrl);
        doNothing().when(mMediator).fetchFavicon(eq(mTemplateUrl), any(PropertyModel.class));

        ListItem item = mMediator.createListItem(mTemplateUrl);

        verify(mMediator).createMenuDelegate(mTemplateUrl);
        verify(mMediator).fetchFavicon(eq(mTemplateUrl), eq(item.model));

        assertEquals(SiteSearchProperties.ViewType.SEARCH_ENGINE, item.type);
        assertEquals("SearchSite", item.model.get(SiteSearchProperties.SITE_NAME));
        assertEquals("site.com", item.model.get(SiteSearchProperties.SITE_SHORTCUT));
        assertEquals(mMenuDelegate, item.model.get(SiteSearchProperties.MENU_DELEGATE));
        assertEquals(
                SearchEngineAssets.getSettingsDefaultFavicon(),
                item.model.get(SiteSearchProperties.ICON));
    }

    @Test
    public void testFetchFavicon_LocalFaviconHit() {
        GURL pageOrigin = new GURL("https://example.com/");
        doReturn("https://example.com/search?q={searchTerms}").when(mTemplateUrl).getURL();
        doReturn(true)
                .when(mFaviconHelperJni)
                .getLocalFaviconImageForURL(anyLong(), any(), any(), anyInt(), anyBoolean(), any());
        PropertyModel model = new PropertyModel(SiteSearchProperties.ALL_KEYS);
        Bitmap localBitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);

        mMediator.fetchFavicon(mTemplateUrl, model);
        verify(mFaviconHelperJni)
                .getLocalFaviconImageForURL(
                        eq(1L),
                        eq(mProfile),
                        eq(pageOrigin),
                        eq(mMediator.mFaviconSize),
                        eq(true),
                        mFaviconCallbackCaptor.capture());

        mFaviconCallbackCaptor.getValue().onFaviconAvailable(localBitmap, pageOrigin);

        assertEquals(
                SearchEngineIcon.fromBitmap(localBitmap), model.get(SiteSearchProperties.ICON));
        verify(mLargeIconBridgeJni, never())
                .getLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
                        anyLong(), any(), any(), anyBoolean(), anyInt(), any());
    }

    @Test
    public void testFetchFavicon_StarterPack_UsesPageFaviconInsteadOfMonochromeVector() {
        GURL pageOrigin = new GURL("chrome://bookmarks/");
        doReturn(StarterPackId.BOOKMARKS).when(mTemplateUrl).getStarterPackId();
        doReturn("chrome://bookmarks/?q={searchTerms}").when(mTemplateUrl).getURL();
        doReturn(true)
                .when(mFaviconHelperJni)
                .getLocalFaviconImageForURL(anyLong(), any(), any(), anyInt(), anyBoolean(), any());
        PropertyModel model = new PropertyModel(SiteSearchProperties.ALL_KEYS);
        Bitmap bookmarkBitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);

        mMediator.fetchFavicon(mTemplateUrl, model);
        verify(mFaviconHelperJni)
                .getLocalFaviconImageForURL(
                        eq(1L),
                        eq(mProfile),
                        eq(pageOrigin),
                        eq(mMediator.mFaviconSize),
                        eq(true),
                        mFaviconCallbackCaptor.capture());

        mFaviconCallbackCaptor.getValue().onFaviconAvailable(bookmarkBitmap, pageOrigin);

        assertEquals(
                SearchEngineIcon.fromBitmap(bookmarkBitmap), model.get(SiteSearchProperties.ICON));
    }

    @Test
    public void testFetchFavicon_LocalMiss_FallsBackToGoogleServerAndCaches() {
        GURL pageOrigin = new GURL("https://example.com/");
        doReturn("https://example.com/search?q={searchTerms}").when(mTemplateUrl).getURL();
        doReturn(true)
                .when(mFaviconHelperJni)
                .getLocalFaviconImageForURL(anyLong(), any(), any(), anyInt(), anyBoolean(), any());
        PropertyModel model = new PropertyModel(SiteSearchProperties.ALL_KEYS);
        Bitmap fetchedBitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);

        mMediator.fetchFavicon(mTemplateUrl, model);
        verify(mFaviconHelperJni)
                .getLocalFaviconImageForURL(
                        eq(1L),
                        eq(mProfile),
                        eq(pageOrigin),
                        eq(mMediator.mFaviconSize),
                        eq(true),
                        mFaviconCallbackCaptor.capture());
        mFaviconCallbackCaptor.getValue().onFaviconAvailable(null, null);

        verify(mLargeIconBridgeJni)
                .getLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
                        anyLong(),
                        eq(mProfile),
                        eq(pageOrigin),
                        eq(true),
                        anyInt(),
                        mServerCallbackCaptor.capture());
        mServerCallbackCaptor.getValue().onRequestComplete(0);
        verify(mLargeIconBridgeJni)
                .getLargeIconForURL(
                        anyLong(),
                        eq(mProfile),
                        eq(pageOrigin),
                        eq(1),
                        eq(mMediator.mFaviconSize),
                        mLargeIconCallbackCaptor.capture());
        mLargeIconCallbackCaptor.getValue().onLargeIconAvailable(fetchedBitmap, 0, false, 0);

        assertEquals(
                SearchEngineIcon.fromBitmap(fetchedBitmap), model.get(SiteSearchProperties.ICON));

        // Second miss uses cached bitmap without hitting Google Favicon Server again.
        clearInvocations(mFaviconHelperJni, mLargeIconBridgeJni);
        PropertyModel secondModel = new PropertyModel(SiteSearchProperties.ALL_KEYS);
        mMediator.fetchFavicon(mTemplateUrl, secondModel);
        verify(mFaviconHelperJni)
                .getLocalFaviconImageForURL(
                        eq(1L),
                        eq(mProfile),
                        eq(pageOrigin),
                        eq(mMediator.mFaviconSize),
                        eq(true),
                        mFaviconCallbackCaptor.capture());
        mFaviconCallbackCaptor.getValue().onFaviconAvailable(null, null);

        assertEquals(
                SearchEngineIcon.fromBitmap(fetchedBitmap),
                secondModel.get(SiteSearchProperties.ICON));
        verify(mLargeIconBridgeJni, never())
                .getLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
                        anyLong(), any(), any(), anyBoolean(), anyInt(), any());
    }

    @Test
    public void testFetchFavicon_IgnoredAfterDestroy() {
        doReturn("https://example.com/search?q={searchTerms}").when(mTemplateUrl).getURL();
        doReturn(true)
                .when(mFaviconHelperJni)
                .getLocalFaviconImageForURL(anyLong(), any(), any(), anyInt(), anyBoolean(), any());
        PropertyModel model =
                new PropertyModel.Builder(SiteSearchProperties.ALL_KEYS)
                        .with(
                                SiteSearchProperties.ICON,
                                SearchEngineAssets.getSettingsDefaultFavicon())
                        .build();

        mMediator.fetchFavicon(mTemplateUrl, model);
        verify(mFaviconHelperJni)
                .getLocalFaviconImageForURL(
                        eq(1L),
                        eq(mProfile),
                        any(),
                        eq(mMediator.mFaviconSize),
                        eq(true),
                        mFaviconCallbackCaptor.capture());

        BaseSiteSearchMediator mediator = mMediator;
        mMediator = null;
        mediator.destroy();
        mFaviconCallbackCaptor
                .getValue()
                .onFaviconAvailable(
                        Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888), GURL.emptyGURL());

        assertEquals(
                SearchEngineAssets.getSettingsDefaultFavicon(),
                model.get(SiteSearchProperties.ICON));
    }

    @Test
    public void testUpdatePositions() {
        PropertyModel model1 = new PropertyModel(SiteSearchProperties.ALL_KEYS);
        PropertyModel model2 = new PropertyModel(SiteSearchProperties.ALL_KEYS);
        PropertyModel model3 = new PropertyModel(SiteSearchProperties.ALL_KEYS);

        mModelList.add(new ListItem(SiteSearchProperties.ViewType.SEARCH_ENGINE, model1));
        mMediator.updatePositions(mModelList);
        assertEquals(
                SiteSearchProperties.ItemPosition.SINGLE,
                model1.get(SiteSearchProperties.POSITION));

        mModelList.add(new ListItem(SiteSearchProperties.ViewType.SEARCH_ENGINE, model2));
        mMediator.updatePositions(mModelList);
        assertEquals(
                SiteSearchProperties.ItemPosition.TOP, model1.get(SiteSearchProperties.POSITION));
        assertEquals(
                SiteSearchProperties.ItemPosition.BOTTOM,
                model2.get(SiteSearchProperties.POSITION));

        mModelList.add(new ListItem(SiteSearchProperties.ViewType.SEARCH_ENGINE, model3));
        mMediator.updatePositions(mModelList);
        assertEquals(
                SiteSearchProperties.ItemPosition.TOP, model1.get(SiteSearchProperties.POSITION));
        assertEquals(
                SiteSearchProperties.ItemPosition.MIDDLE,
                model2.get(SiteSearchProperties.POSITION));
        assertEquals(
                SiteSearchProperties.ItemPosition.BOTTOM,
                model3.get(SiteSearchProperties.POSITION));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.STARTER_PACK_EXPANSION)
    public void testFilterTemplateUrls_AimStarterPackDisabled() {
        doReturn(false).when(mAimEligibilityNativesMock).isAimStarterPackEnabled(mProfile);

        TemplateUrl normalEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.NONE).when(normalEngine).getStarterPackId();

        TemplateUrl aimEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.AI_MODE).when(aimEngine).getStarterPackId();

        List<TemplateUrl> urls = List.of(normalEngine, aimEngine);
        List<TemplateUrl> filtered = mMediator.filterTemplateUrls(urls);

        assertEquals(1, filtered.size());
        assertEquals(normalEngine, filtered.get(0));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.STARTER_PACK_EXPANSION)
    public void testFilterTemplateUrls_AimStarterPackEnabled() {
        TemplateUrl normalEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.NONE).when(normalEngine).getStarterPackId();

        TemplateUrl aimEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.AI_MODE).when(aimEngine).getStarterPackId();

        List<TemplateUrl> urls = List.of(normalEngine, aimEngine);
        List<TemplateUrl> filtered = mMediator.filterTemplateUrls(urls);

        assertEquals(2, filtered.size());
        assertEquals(normalEngine, filtered.get(0));
        assertEquals(aimEngine, filtered.get(1));
    }

    @Test
    @DisableFeatures(OmniboxFeatureList.STARTER_PACK_EXPANSION)
    public void testFilterTemplateUrls_GeminiStarterPackDisabled_FeatureFlag() {
        doReturn(0).when(mPrefServiceMock).getInteger(Pref.GEMINI_SETTINGS);

        TemplateUrl normalEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.NONE).when(normalEngine).getStarterPackId();

        TemplateUrl geminiEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.GEMINI).when(geminiEngine).getStarterPackId();

        List<TemplateUrl> urls = List.of(normalEngine, geminiEngine);
        List<TemplateUrl> filtered = mMediator.filterTemplateUrls(urls);

        assertEquals(1, filtered.size());
        assertEquals(normalEngine, filtered.get(0));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.STARTER_PACK_EXPANSION)
    public void testFilterTemplateUrls_GeminiStarterPackDisabled_PrefSetting() {
        // Disable via pref (non-zero value).
        doReturn(1).when(mPrefServiceMock).getInteger(Pref.GEMINI_SETTINGS);

        TemplateUrl normalEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.NONE).when(normalEngine).getStarterPackId();

        TemplateUrl geminiEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.GEMINI).when(geminiEngine).getStarterPackId();

        List<TemplateUrl> urls = List.of(normalEngine, geminiEngine);
        List<TemplateUrl> filtered = mMediator.filterTemplateUrls(urls);

        assertEquals(1, filtered.size());
        assertEquals(normalEngine, filtered.get(0));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.STARTER_PACK_EXPANSION)
    public void testFilterTemplateUrls_GeminiStarterPackEnabled() {
        // Enable via pref (0 value).
        doReturn(0).when(mPrefServiceMock).getInteger(Pref.GEMINI_SETTINGS);

        TemplateUrl normalEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.NONE).when(normalEngine).getStarterPackId();

        TemplateUrl geminiEngine = mock(TemplateUrl.class);
        doReturn(StarterPackId.GEMINI).when(geminiEngine).getStarterPackId();

        List<TemplateUrl> urls = List.of(normalEngine, geminiEngine);
        List<TemplateUrl> filtered = mMediator.filterTemplateUrls(urls);

        assertEquals(2, filtered.size());
        assertEquals(normalEngine, filtered.get(0));
        assertEquals(geminiEngine, filtered.get(1));
    }
}
