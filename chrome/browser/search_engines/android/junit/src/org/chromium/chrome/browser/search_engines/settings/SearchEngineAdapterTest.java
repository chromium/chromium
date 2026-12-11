// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.search_engines.settings;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.contains;
import static org.hamcrest.Matchers.notNullValue;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.components.search_engines.TemplateUrlTestHelpers.buildMockTemplateUrl;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;

import androidx.core.widget.ImageViewCompat;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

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
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.version_info.VersionInfo;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.regional_capabilities.RegionalCapabilitiesServiceFactory;
import org.chromium.chrome.browser.search_engines.R;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.components.favicon.GoogleFaviconServerRequestStatus;
import org.chromium.components.favicon.IconType;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridge.GoogleFaviconServerCallback;
import org.chromium.components.favicon.LargeIconBridge.LargeIconCallback;
import org.chromium.components.favicon.LargeIconBridgeJni;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.regional_capabilities.RegionalCapabilitiesService;
import org.chromium.components.search_engines.PrepopulatedAndRecentlyVisitedTemplateURLs;
import org.chromium.components.search_engines.SearchEngineAssets;
import org.chromium.components.search_engines.SearchEngineAssets.SearchEngineIcon;
import org.chromium.components.search_engines.SearchEngineSettingsDataProvider;
import org.chromium.components.search_engines.TemplateUrl;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.ui.base.TestActivity;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link SearchEngineAdapter}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    OmniboxFeatureList.OMNIBOX_SITE_SEARCH,
    ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2,
    ChromeFeatureList.PREPOPULATED_ENGINES_SHADOW_VARIANTS
})
public class SearchEngineAdapterTest {
    public @Rule MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    private @Mock Profile mProfile;
    private @Mock TemplateUrlService mTemplateUrlService;
    private @Mock SearchEngineSettingsDataProvider mSettingsDataProvider;
    private @Mock RegionalCapabilitiesService mRegionalCapabilities;
    private @Mock LargeIconBridge.Natives mLargeIconBridgeNativeMock;
    private @Mock FaviconHelper.Natives mFaviconHelperJniMock;
    private @Mock LargeIconBridge mMockLargeIconBridge;
    private @Mock SearchEngineAssets mMockSearchEngineAssets;
    private @Captor ArgumentCaptor<Callback<SearchEngineIcon>> mIconCallbackCaptor;
    private @Captor ArgumentCaptor<GoogleFaviconServerCallback> mServerCallbackCaptor;
    private @Captor ArgumentCaptor<LargeIconCallback> mLargeIconCallbackCaptor;
    private Context mContext;

    @Before
    public void setUp() {
        LargeIconBridgeJni.setInstanceForTesting(mLargeIconBridgeNativeMock);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJniMock);
        lenient().doReturn(1L).when(mFaviconHelperJniMock).init();
        mActivityScenarioRule.getScenario().onActivity(activity -> mContext = activity);
        doReturn(mSettingsDataProvider).when(mTemplateUrlService).createSettingsDataProvider();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        RegionalCapabilitiesServiceFactory.setInstanceForTesting(mRegionalCapabilities);
    }

    @Test
    public void testSortAndFilterUnnecessaryTemplateUrl_PrepopulatedEnginesSorting() {
        String name = "prepopulated";
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl(name, 1, lastVisitedTime);
        TemplateUrl p2 = buildMockTemplateUrl(name, 2, lastVisitedTime);
        TemplateUrl p3 = buildMockTemplateUrl(name, 3, lastVisitedTime);
        TemplateUrl p4 = buildMockTemplateUrl(name, 4, lastVisitedTime);

        List<TemplateUrl> templateUrls = List.of(p2, p1, p4, p3);
        TemplateUrl[] expectedSortedUrls = new TemplateUrl[] {p1, p2, p3, p4};
        TemplateUrl[] expectedNonSortedUrls = new TemplateUrl[] {p2, p1, p4, p3};

        // When computing the list for the new settings in the EEA, don't re-sort prepopulated
        // engines.

        List<TemplateUrl> modifiedList = new ArrayList<>(templateUrls);
        SearchEngineAdapter.sortAndFilterUnnecessaryTemplateUrl(
                modifiedList, p3, /* isEeaChoiceCountry= */ true);
        assertThat(modifiedList, contains(expectedNonSortedUrls));

        // In all the other cases (old settings or out of EEA), keep sorting by ID.

        modifiedList = new ArrayList<>(templateUrls);
        SearchEngineAdapter.sortAndFilterUnnecessaryTemplateUrl(
                modifiedList, p3, /* isEeaChoiceCountry= */ false);
        assertThat(modifiedList, contains(expectedSortedUrls));
    }

    @Test
    public void testSortAndFilterUnnecessaryTemplateUrl_PrePopBeforeCustom() {
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated1", 1, lastVisitedTime);
        TemplateUrl p2 = buildMockTemplateUrl("prepopulated2", 2, lastVisitedTime);
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0, lastVisitedTime);

        List<TemplateUrl> templateUrls = new ArrayList<>(List.of(p1, c1, p2));
        checkSortAndFilterOutput(templateUrls, p1, List.of(p1, p2, c1));
    }

    @Test
    public void testSortAndFilterUnnecessaryTemplateUrl_CustomSortedByRecency() {
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0, lastVisitedTime);
        TemplateUrl c2 = buildMockTemplateUrl("custom2", 0, lastVisitedTime - 1);
        TemplateUrl c3 = buildMockTemplateUrl("custom3", 0, lastVisitedTime - 2);

        List<TemplateUrl> templateUrls = new ArrayList<>(List.of(c3, c1, c2));
        checkSortAndFilterOutput(
                templateUrls, buildMockTemplateUrl("default", 0, 0), List.of(c1, c2, c3));
    }

    @Test
    public void testSortAndFilterUnnecessaryTemplateUrl_DefaultCustomSortedUp() {
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated", 1, lastVisitedTime - 5);
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0, lastVisitedTime);
        TemplateUrl c2 = buildMockTemplateUrl("custom2", 0, lastVisitedTime - 1);
        TemplateUrl c3 = buildMockTemplateUrl("custom3", 0, lastVisitedTime - 2);

        List<TemplateUrl> templateUrls = new ArrayList<>(List.of(c3, c1, c2, p1));
        checkSortAndFilterOutput(templateUrls, c2, List.of(p1, c2, c1, c3));
    }

    @Test
    public void testSortAndFilterUnnecessaryTemplateUrl_equalInstancesNotReordered() {
        String name = "prepopulated";
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl(name, 0, lastVisitedTime, 42);
        TemplateUrl p2 = buildMockTemplateUrl(name, 0, lastVisitedTime, 42);
        TemplateUrl p3 = buildMockTemplateUrl(name, 0, lastVisitedTime, 42);

        List<TemplateUrl> templateUrls = new ArrayList<>(List.of(p2, p1, p3));
        checkSortAndFilterOutput(templateUrls, p3, List.of(p2, p1, p3));

        // Instead of using the test helper, call the method directly and explicitly compare
        // identity for the output instead of equality here, as all instances are equal.
        SearchEngineAdapter.sortAndFilterUnnecessaryTemplateUrl(
                templateUrls, p3, /* isEeaChoiceCountry= */ true);

        Assert.assertSame(templateUrls.get(0), p2);
        Assert.assertSame(templateUrls.get(1), p1);
        Assert.assertSame(templateUrls.get(2), p3);
    }

    @Test
    public void testSortAndFilterUnnecessaryTemplateUrl_LimitsCustomCount() {
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated", 1, lastVisitedTime);
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0, lastVisitedTime);
        TemplateUrl c2 = buildMockTemplateUrl("custom2", 0, lastVisitedTime);
        TemplateUrl c3 = buildMockTemplateUrl("custom3", 0, lastVisitedTime);
        TemplateUrl c4 = buildMockTemplateUrl("custom4", 0, lastVisitedTime);
        TemplateUrl c5 = buildMockTemplateUrl("custom5", 0, lastVisitedTime);

        List<TemplateUrl> templateUrls = new ArrayList<>(List.of(p1, c1, c2, c3, c4, c5));
        checkSortAndFilterOutput(templateUrls, p1, List.of(p1, c1, c2, c3));
    }

    @Test
    public void testSortAndFilterUnnecessaryTemplateUrl_LimitsCustomCountDseNotCounting() {
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated", 1, lastVisitedTime);
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0, lastVisitedTime);
        TemplateUrl c2 = buildMockTemplateUrl("custom2", 0, lastVisitedTime);
        TemplateUrl c3 = buildMockTemplateUrl("custom3", 0, lastVisitedTime);
        TemplateUrl c4 = buildMockTemplateUrl("custom4", 0, lastVisitedTime);
        TemplateUrl c5 = buildMockTemplateUrl("custom5", 0, lastVisitedTime);

        List<TemplateUrl> templateUrls = new ArrayList<>(List.of(p1, c1, c2, c3, c4, c5));
        checkSortAndFilterOutput(templateUrls, c1, List.of(p1, c1, c2, c3, c4));
    }

    @Test
    public void testSortAndFilterUnnecessaryTemplateUrl_RemovesOldCustom() {
        long recentTime = System.currentTimeMillis();
        long pastCutoffTime =
                System.currentTimeMillis() - SearchEngineAdapter.MAX_DISPLAY_TIME_SPAN_MS - 1;
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated", 1, pastCutoffTime);
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0, recentTime);
        TemplateUrl c2 = buildMockTemplateUrl("custom2", 0, pastCutoffTime);
        TemplateUrl c3 = buildMockTemplateUrl("custom3", 0, pastCutoffTime);

        List<TemplateUrl> templateUrls = new ArrayList<>(List.of(p1, c1, c2, c3));
        checkSortAndFilterOutput(templateUrls, c3, List.of(p1, c3, c1));
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.OMNIBOX_SITE_SEARCH)
    public void testSortAndFilterUnnecessaryTemplateUrl_DisableRecentSearchEngines() {
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated", 1, lastVisitedTime);
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0, lastVisitedTime);
        TemplateUrl r1 = buildMockTemplateUrl("recent1", 0, lastVisitedTime);
        TemplateUrl r2 = buildMockTemplateUrl("recent2", 0, lastVisitedTime);

        List<TemplateUrl> templateUrls = new ArrayList<>(List.of(p1, c1, r1, r2));
        checkSortAndFilterOutput(templateUrls, c1, List.of(p1, c1));
    }

    /**
     * Calls {@link SearchEngineAdapter#sortAndFilterUnnecessaryTemplateUrl} twice to verify that
     * the outputs are consistent. The first time it indicates that the user is in the EEA, and the
     * second that they are not. Other inputs are kept the same.
     */
    private void checkSortAndFilterOutput(
            List<TemplateUrl> input,
            TemplateUrl defaultSearchEngine,
            List<TemplateUrl> expectedOutput) {
        List<TemplateUrl> modifiedList = new ArrayList<>(input);
        SearchEngineAdapter.sortAndFilterUnnecessaryTemplateUrl(
                modifiedList, defaultSearchEngine, /* isEeaChoiceCountry= */ true);
        assertThat(modifiedList, contains(expectedOutput.toArray()));

        modifiedList = new ArrayList<>(input);
        SearchEngineAdapter.sortAndFilterUnnecessaryTemplateUrl(
                modifiedList, defaultSearchEngine, /* isEeaChoiceCountry= */ false);
        assertThat(modifiedList, contains(expectedOutput.toArray()));

        modifiedList = new ArrayList<>(input);
        SearchEngineAdapter.sortAndFilterUnnecessaryTemplateUrl(
                modifiedList, defaultSearchEngine, /* isEeaChoiceCountry= */ true);
        assertThat(modifiedList, contains(expectedOutput.toArray()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2)
    public void testGetView_New() {
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated1", 1);
        TemplateUrl p2 = buildMockTemplateUrl("", 2);
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new PrepopulatedAndRecentlyVisitedTemplateURLs(List.of(p1, p2), List.of(c1)))
                .when(mSettingsDataProvider)
                .getPrepopulatedAndRecentlyVisitedTemplateURLs();
        doReturn(p2).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);

        var adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        adapter.start();

        assertEquals(4, adapter.getCount());

        // Checking the data that was used to render the view.
        assertEquals(SearchEngineAdapter.ViewType.ITEM, adapter.getItemViewType(0));
        View v = adapter.getView(0, null, null);
        verify(p1, atLeastOnce()).getShortName();
        assertEquals(View.VISIBLE, v.findViewById(R.id.url).getVisibility());
        assertThat(v.findViewById(R.id.logo), notNullValue());

        assertEquals(SearchEngineAdapter.ViewType.ITEM, adapter.getItemViewType(1));
        v = adapter.getView(1, null, null);
        verify(p2, atLeastOnce()).getShortName();
        assertEquals(View.GONE, v.findViewById(R.id.url).getVisibility()); // Because no keyword.
        assertThat(v.findViewById(R.id.logo), notNullValue());

        assertEquals(SearchEngineAdapter.ViewType.DIVIDER, adapter.getItemViewType(2));
        assertNotNull(adapter.getView(2, null, null));

        assertEquals(SearchEngineAdapter.ViewType.ITEM, adapter.getItemViewType(3));
        v = adapter.getView(3, null, null);
        verify(c1, atLeastOnce()).getShortName();
        assertEquals(View.VISIBLE, v.findViewById(R.id.url).getVisibility());
        assertThat(v.findViewById(R.id.logo), notNullValue());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2)
    public void refreshData_unknownDseAddedToRecents() {
        // Avoid JavaExceptionReporter misfires on bots that test official builds.
        if (VersionInfo.isOfficialBuild()) return;
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated1", 1, lastVisitedTime);
        TemplateUrl p2 = buildMockTemplateUrl("prepopulated2", 2, lastVisitedTime);
        TemplateUrl unknownDse = buildMockTemplateUrl("unknown", 0, lastVisitedTime);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new PrepopulatedAndRecentlyVisitedTemplateURLs(List.of(p1, p2), List.of()))
                .when(mSettingsDataProvider)
                .getPrepopulatedAndRecentlyVisitedTemplateURLs();
        doReturn(unknownDse).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);

        var adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        adapter.start();

        // The adapter will show 2 prepopulated engines, a divider, and the unknown DSE.
        assertEquals(4, adapter.getCount());
        assertEquals(p1.getKeyword(), adapter.getItem(0).getKeyword());
        assertEquals(p2.getKeyword(), adapter.getItem(1).getKeyword());
        // Item 2 is a divider.
        assertEquals(unknownDse.getKeyword(), adapter.getItem(3).getKeyword());
        assertEquals("3", adapter.getValueForTesting());

        // Subsequent refreshes with the same engines should exit early via didSearchEnginesChange
        // without re-snapshotting or duplicating the fallback DSE.
        clearInvocations(p1, p2, unknownDse);
        adapter.onTemplateURLServiceChanged();
        assertEquals(4, adapter.getCount());
        verify(unknownDse, never()).getShortName();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2)
    public void refreshData_dseSuppressedByPolicy() {
        // Avoid JavaExceptionReporter misfires on bots that test official builds.
        if (VersionInfo.isOfficialBuild()) return;
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated1", 1, lastVisitedTime);
        TemplateUrl p2 = buildMockTemplateUrl("prepopulated2", 2, lastVisitedTime);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new PrepopulatedAndRecentlyVisitedTemplateURLs(List.of(p1, p2), List.of()))
                .when(mSettingsDataProvider)
                .getPrepopulatedAndRecentlyVisitedTemplateURLs();
        doReturn(null).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);

        var adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        adapter.start();

        // The adapter will show 2 prepopulated engines, a divider, and the unknown DSE.
        assertEquals(2, adapter.getCount());
        assertEquals(p1.getKeyword(), adapter.getItem(0).getKeyword());
        assertEquals(p2.getKeyword(), adapter.getItem(1).getKeyword());
    }

    @Test
    public void testGetView_Legacy() {
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated1", 1);
        TemplateUrl p2 = buildMockTemplateUrl("", 2);
        TemplateUrl c1 = buildMockTemplateUrl("custom1", 0);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1, p2, c1))).when(mTemplateUrlService).getTemplateUrls();
        doReturn(p2).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);

        doReturn(false).when(mRegionalCapabilities).isInSearchEngineChoiceScreenRegion();
        RegionalCapabilitiesServiceFactory.setInstanceForTesting(mRegionalCapabilities);

        var adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        adapter.start();

        assertEquals(4, adapter.getCount());

        // Checking the data that was used to render the view.
        assertEquals(SearchEngineAdapter.ViewType.ITEM, adapter.getItemViewType(0));
        View v = adapter.getView(0, null, null);
        verify(p1, atLeastOnce()).getShortName();
        assertEquals(View.VISIBLE, v.findViewById(R.id.url).getVisibility());
        assertThat(v.findViewById(R.id.logo), notNullValue());

        assertEquals(SearchEngineAdapter.ViewType.ITEM, adapter.getItemViewType(1));
        v = adapter.getView(1, null, null);
        verify(p2, atLeastOnce()).getShortName();
        assertEquals(View.GONE, v.findViewById(R.id.url).getVisibility()); // Because no keyword.
        assertThat(v.findViewById(R.id.logo), notNullValue());

        assertEquals(SearchEngineAdapter.ViewType.DIVIDER, adapter.getItemViewType(2));
        assertNotNull(adapter.getView(2, null, null));

        assertEquals(SearchEngineAdapter.ViewType.ITEM, adapter.getItemViewType(3));
        v = adapter.getView(3, null, null);
        verify(c1, atLeastOnce()).getShortName();
        assertEquals(View.VISIBLE, v.findViewById(R.id.url).getVisibility());
        assertThat(v.findViewById(R.id.logo), notNullValue());
    }

    @Test
    public void refreshData_unknownDseAddedToRecents_Legacy() {
        // Avoid JavaExceptionReporter misfires on bots that test official builds.
        if (VersionInfo.isOfficialBuild()) return;
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated1", 1, lastVisitedTime);
        TemplateUrl p2 = buildMockTemplateUrl("prepopulated2", 2, lastVisitedTime);
        TemplateUrl unknownDse = buildMockTemplateUrl("unknown", 0, lastVisitedTime);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1, p2))).when(mTemplateUrlService).getTemplateUrls();
        doReturn(unknownDse).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);

        // Test for non-EEA country.
        doReturn(false).when(mRegionalCapabilities).isInSearchEngineChoiceScreenRegion();
        RegionalCapabilitiesServiceFactory.setInstanceForTesting(mRegionalCapabilities);

        var adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        adapter.start();

        // The adapter will show 2 prepopulated engines, a divider, and the unknown DSE.
        assertEquals(4, adapter.getCount());
        assertEquals(p1.getKeyword(), adapter.getItem(0).getKeyword());
        assertEquals(p2.getKeyword(), adapter.getItem(1).getKeyword());
        // Item 2 is a divider.
        assertEquals(unknownDse.getKeyword(), adapter.getItem(3).getKeyword());
        assertEquals("3", adapter.getValueForTesting());

        // Test for EEA country.
        doReturn(true).when(mRegionalCapabilities).isInSearchEngineChoiceScreenRegion();
        RegionalCapabilitiesServiceFactory.setInstanceForTesting(mRegionalCapabilities);

        adapter = new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        adapter.start();

        // The adapter will show 2 prepopulated engines, a divider, and the unknown DSE.
        assertEquals(4, adapter.getCount());
        assertEquals(p1.getKeyword(), adapter.getItem(0).getKeyword());
        assertEquals(p2.getKeyword(), adapter.getItem(1).getKeyword());
        // Item 2 is a divider.
        assertEquals(unknownDse.getKeyword(), adapter.getItem(3).getKeyword());
        assertEquals("3", adapter.getValueForTesting());
    }

    @Test
    public void refreshData_dseSuppressedByPolicy_Legacy() {
        // Avoid JavaExceptionReporter misfires on bots that test official builds.
        if (VersionInfo.isOfficialBuild()) return;
        long lastVisitedTime = System.currentTimeMillis();
        TemplateUrl p1 = buildMockTemplateUrl("prepopulated1", 1, lastVisitedTime);
        TemplateUrl p2 = buildMockTemplateUrl("prepopulated2", 2, lastVisitedTime);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1, p2))).when(mTemplateUrlService).getTemplateUrls();
        doReturn(null).when(mTemplateUrlService).getDefaultSearchEngineTemplateUrl();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);

        // Test for non-EEA country.
        doReturn(false).when(mRegionalCapabilities).isInSearchEngineChoiceScreenRegion();
        RegionalCapabilitiesServiceFactory.setInstanceForTesting(mRegionalCapabilities);

        var adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        adapter.start();

        // The adapter will show 2 prepopulated engines, a divider, and the unknown DSE.
        assertEquals(2, adapter.getCount());
        assertEquals(p1.getKeyword(), adapter.getItem(0).getKeyword());
        assertEquals(p2.getKeyword(), adapter.getItem(1).getKeyword());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2)
    @DisableFeatures(OmniboxFeatureList.OMNIBOX_SITE_SEARCH)
    public void refreshData_V2_doesNotDereferenceStaleTemplateUrls() {
        TemplateUrl p1 = buildMockTemplateUrl("p1", 1);
        TemplateUrl r1 = buildMockTemplateUrl("r1", 0);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new PrepopulatedAndRecentlyVisitedTemplateURLs(List.of(p1), List.of(r1)))
                .when(mSettingsDataProvider)
                .getPrepopulatedAndRecentlyVisitedTemplateURLs();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);

        var adapter = new SearchEngineAdapter(mContext, mProfile, null);
        adapter.start();

        // New list: r1 is replaced by r2.
        TemplateUrl r2 = buildMockTemplateUrl("r2", 0);
        doReturn(new PrepopulatedAndRecentlyVisitedTemplateURLs(List.of(p1), List.of(r2)))
                .when(mSettingsDataProvider)
                .getPrepopulatedAndRecentlyVisitedTemplateURLs();

        // Simulate r1 being freed in native.
        clearInvocations(r1);

        // This should not crash if the fix is correct.
        adapter.onTemplateURLServiceChanged();

        verify(r1, never()).getKeyword();
        verify(r1, never()).getShortName();
        verify(r1, never()).getIsPrepopulated();
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2,
        OmniboxFeatureList.OMNIBOX_SITE_SEARCH
    })
    public void refreshData_Legacy_doesNotDereferenceStaleTemplateUrls() {
        TemplateUrl p1 = buildMockTemplateUrl("p1", 1);
        TemplateUrl r1 = buildMockTemplateUrl("r1", 0);

        doReturn(true).when(mTemplateUrlService).isLoaded();
        // In legacy mode, it uses getTemplateUrls() and sorts them.
        doReturn(new ArrayList<>(List.of(p1, r1))).when(mTemplateUrlService).getTemplateUrls();
        TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
        RegionalCapabilitiesServiceFactory.setInstanceForTesting(mRegionalCapabilities);

        var adapter = new SearchEngineAdapter(mContext, mProfile, null);
        adapter.start();

        // New list: r1 is replaced by r2.
        TemplateUrl r2 = buildMockTemplateUrl("r2", 0);
        doReturn(new ArrayList<>(List.of(p1, r2))).when(mTemplateUrlService).getTemplateUrls();

        // Simulate r1 being freed in native.
        clearInvocations(r1);

        // This should not crash if the fix is correct.
        adapter.onTemplateURLServiceChanged();

        verify(r1, never()).getKeyword();
        verify(r1, never()).getShortName();
        verify(r1, never()).getIsPrepopulated();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2)
    public void startAndRefresh_recordsMetricsAndDestroysProvider() {
        TemplateUrl p1 = buildMockTemplateUrl("p1", 1);
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new PrepopulatedAndRecentlyVisitedTemplateURLs(List.of(p1), List.of()))
                .when(mSettingsDataProvider)
                .getPrepopulatedAndRecentlyVisitedTemplateURLs();

        var adapter = new SearchEngineAdapter(mContext, mProfile, null);
        adapter.start();

        // Verifies maybeRecordSettingsPageLoadMetrics is called with displayed engines on start.
        verify(mSettingsDataProvider)
                .maybeRecordSettingsPageLoadMetrics(List.of(List.of(p1), List.of()));

        // Unchanged refresh returns early before calling maybeRecordSettingsPageLoadMetrics again.
        adapter.onTemplateURLServiceChanged();
        verify(mSettingsDataProvider, times(1))
                .maybeRecordSettingsPageLoadMetrics(List.of(List.of(p1), List.of()));

        // Destroying adapter closes the data provider.
        adapter.destroy();
        verify(mSettingsDataProvider).close();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2)
    @EnableFeatures(ChromeFeatureList.PREPOPULATED_ENGINES_SHADOW_VARIANTS)
    public void testLegacyPath_ThrowsWhenShadowVariantsEnabled() {
        doReturn(true).when(mTemplateUrlService).isLoaded();

        SearchEngineAdapter adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        assertThrows(AssertionError.class, adapter::start);
    }

    /**
     * Covers the intended end state of the rollout, where both flags are on. The V2 path must be
     * taken, so the legacy assert must not fire and metrics must still be recorded.
     */
    @Test
    @EnableFeatures({
        ChromeFeatureList.SEARCH_SETTINGS_UPDATE_V2,
        ChromeFeatureList.PREPOPULATED_ENGINES_SHADOW_VARIANTS
    })
    public void startAndRefresh_v2PathWithShadowVariantsEnabled() {
        TemplateUrl p1 = buildMockTemplateUrl("p1", 1);
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new PrepopulatedAndRecentlyVisitedTemplateURLs(List.of(p1), List.of()))
                .when(mSettingsDataProvider)
                .getPrepopulatedAndRecentlyVisitedTemplateURLs();

        SearchEngineAdapter adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null);
        adapter.start();

        verify(mSettingsDataProvider).getPrepopulatedAndRecentlyVisitedTemplateURLs();
        verify(mSettingsDataProvider)
                .maybeRecordSettingsPageLoadMetrics(List.of(List.of(p1), List.of()));

        adapter.destroy();
        verify(mSettingsDataProvider).close();
    }

    private SearchEngineAdapter createAdapterWithMockIconDependencies() {
        return new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null) {
            @Override
            LargeIconBridge createLargeIconBridge() {
                return mMockLargeIconBridge;
            }

            @Override
            SearchEngineAssets createSearchEngineAssets() {
                return mMockSearchEngineAssets;
            }
        };
    }

    @Test
    public void getView_usesSearchEngineAssetsBitmapIconAndClearsTint() {
        TemplateUrl p1 = buildMockTemplateUrl("bing", 1);
        GURL pageUrl = new GURL("https://www.bing.com/");
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1))).when(mTemplateUrlService).getTemplateUrls();
        doReturn(p1).when(mTemplateUrlService).getTemplateUrlForKeyword("bing");
        doReturn(pageUrl.getSpec())
                .when(mTemplateUrlService)
                .getSearchEngineUrlFromTemplateUrl("bing");

        SearchEngineAdapter adapter = createAdapterWithMockIconDependencies();
        adapter.start();

        View view = adapter.getView(0, null, new FrameLayout(mContext));
        ImageView logoView = view.findViewById(R.id.logo);
        // Default placeholder is the monochrome globe icon and tinted.
        assertEquals(
                R.drawable.ic_globe_48dp, shadowOf(logoView.getDrawable()).getCreatedFromResId());
        assertNotNull(ImageViewCompat.getImageTintList(logoView));

        verify(mMockSearchEngineAssets)
                .retrieveFavicon(
                        eq(mTemplateUrlService), eq(p1), anyInt(), mIconCallbackCaptor.capture());

        Bitmap bitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        mIconCallbackCaptor.getValue().onResult(SearchEngineIcon.fromBitmap(bitmap));

        assertSame(bitmap, ((BitmapDrawable) logoView.getDrawable()).getBitmap());
        assertNull(ImageViewCompat.getImageTintList(logoView));

        // Subsequent bind returns the cached icon synchronously without calling retrieveFavicon.
        View view2 = adapter.getView(0, null, new FrameLayout(mContext));
        ImageView logoView2 = view2.findViewById(R.id.logo);
        assertSame(bitmap, ((BitmapDrawable) logoView2.getDrawable()).getBitmap());
        assertNull(ImageViewCompat.getImageTintList(logoView2));
        verify(mMockSearchEngineAssets, times(1)).retrieveFavicon(any(), any(), anyInt(), any());
    }

    @Test
    public void getView_appliesTintForMonochromeSearchEngineIcon() {
        TemplateUrl p1 = buildMockTemplateUrl("custom", 1);
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1))).when(mTemplateUrlService).getTemplateUrls();
        doReturn(p1).when(mTemplateUrlService).getTemplateUrlForKeyword("custom");
        doReturn("https://example.com/")
                .when(mTemplateUrlService)
                .getSearchEngineUrlFromTemplateUrl("custom");

        SearchEngineAdapter adapter = createAdapterWithMockIconDependencies();
        adapter.start();

        View view = adapter.getView(0, null, new FrameLayout(mContext));
        ImageView logoView = view.findViewById(R.id.logo);

        verify(mMockSearchEngineAssets)
                .retrieveFavicon(
                        eq(mTemplateUrlService), eq(p1), anyInt(), mIconCallbackCaptor.capture());

        // Clear placeholder tint so the assertion verifies the callback itself applies tint.
        ImageViewCompat.setImageTintList(logoView, null);
        mIconCallbackCaptor
                .getValue()
                .onResult(
                        SearchEngineIcon.fromDrawableRes(
                                R.drawable.ic_search_24dp, /* isMonochrome= */ true));

        assertEquals(
                R.drawable.ic_search_24dp, shadowOf(logoView.getDrawable()).getCreatedFromResId());
        assertEquals(
                mContext.getColorStateList(R.color.default_icon_color_tint_list),
                ImageViewCompat.getImageTintList(logoView));
    }

    @Test
    public void getView_fallsBackToGoogleServerAndCachesOnNullMiss() {
        TemplateUrl p1 = buildMockTemplateUrl("bing", 1);
        GURL pageUrl = new GURL("https://www.bing.com/");
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1))).when(mTemplateUrlService).getTemplateUrls();
        doReturn(p1).when(mTemplateUrlService).getTemplateUrlForKeyword("bing");
        doReturn(pageUrl.getSpec())
                .when(mTemplateUrlService)
                .getSearchEngineUrlFromTemplateUrl("bing");

        SearchEngineAdapter adapter = createAdapterWithMockIconDependencies();
        adapter.start();

        FrameLayout parent = new FrameLayout(mContext);
        View view1 = adapter.getView(0, null, parent);
        ImageView logoView1 = view1.findViewById(R.id.logo);

        verify(mMockSearchEngineAssets)
                .retrieveFavicon(
                        eq(mTemplateUrlService), eq(p1), anyInt(), mIconCallbackCaptor.capture());
        mIconCallbackCaptor.getValue().onResult(null);

        verify(mMockLargeIconBridge)
                .getLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
                        eq(pageUrl), anyBoolean(), any(), mServerCallbackCaptor.capture());
        mServerCallbackCaptor
                .getValue()
                .onRequestComplete(GoogleFaviconServerRequestStatus.SUCCESS);

        verify(mMockLargeIconBridge)
                .getLargeIconForUrl(
                        eq(pageUrl), eq(1), anyInt(), mLargeIconCallbackCaptor.capture());

        Bitmap fetchedBitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        mLargeIconCallbackCaptor
                .getValue()
                .onLargeIconAvailable(fetchedBitmap, 0, false, IconType.FAVICON);
        assertSame(fetchedBitmap, ((BitmapDrawable) logoView1.getDrawable()).getBitmap());
        assertNull(ImageViewCompat.getImageTintList(logoView1));

        // Second bind for the same pageUrl reuses mIconCache synchronously without flashing the
        // placeholder or re-querying SearchEngineAssets / Google server.
        View view2 = adapter.getView(0, null, parent);
        ImageView logoView2 = view2.findViewById(R.id.logo);

        assertSame(fetchedBitmap, ((BitmapDrawable) logoView2.getDrawable()).getBitmap());
        assertNull(ImageViewCompat.getImageTintList(logoView2));
        verify(mMockSearchEngineAssets, times(1)).retrieveFavicon(any(), any(), anyInt(), any());
        verify(mMockLargeIconBridge, times(1))
                .getLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
                        any(), anyBoolean(), any(), any());
    }

    @Test
    public void getView_ignoresStaleCallbackAfterViewRecycled() {
        TemplateUrl p1 = buildMockTemplateUrl("bing", 1);
        TemplateUrl p2 = buildMockTemplateUrl("yahoo", 2);
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1, p2))).when(mTemplateUrlService).getTemplateUrls();
        doReturn(p1).when(mTemplateUrlService).getTemplateUrlForKeyword("bing");
        doReturn(p2).when(mTemplateUrlService).getTemplateUrlForKeyword("yahoo");
        doReturn("https://www.bing.com/")
                .when(mTemplateUrlService)
                .getSearchEngineUrlFromTemplateUrl("bing");
        doReturn("https://www.yahoo.com/")
                .when(mTemplateUrlService)
                .getSearchEngineUrlFromTemplateUrl("yahoo");

        SearchEngineAdapter adapter = createAdapterWithMockIconDependencies();
        adapter.start();

        FrameLayout parent = new FrameLayout(mContext);
        View convertView = adapter.getView(0, null, parent);
        verify(mMockSearchEngineAssets)
                .retrieveFavicon(
                        eq(mTemplateUrlService), eq(p1), anyInt(), mIconCallbackCaptor.capture());
        Callback<SearchEngineIcon> firstCallback = mIconCallbackCaptor.getValue();

        // Recycle convertView for position 1 before position 0's callback resolves.
        adapter.getView(1, convertView, parent);
        verify(mMockSearchEngineAssets)
                .retrieveFavicon(
                        eq(mTemplateUrlService), eq(p2), anyInt(), mIconCallbackCaptor.capture());
        Callback<SearchEngineIcon> secondCallback = mIconCallbackCaptor.getValue();

        Bitmap yahooBitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        Bitmap bingBitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        secondCallback.onResult(SearchEngineIcon.fromBitmap(yahooBitmap));
        firstCallback.onResult(SearchEngineIcon.fromBitmap(bingBitmap));

        ImageView logoView = convertView.findViewById(R.id.logo);
        assertSame(yahooBitmap, ((BitmapDrawable) logoView.getDrawable()).getBitmap());
    }

    @Test
    public void stop_destroysSearchEngineAssetsAndIgnoresLateCallback() {
        TemplateUrl p1 = buildMockTemplateUrl("bing", 1);
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1))).when(mTemplateUrlService).getTemplateUrls();
        doReturn(p1).when(mTemplateUrlService).getTemplateUrlForKeyword("bing");
        doReturn("https://www.bing.com/")
                .when(mTemplateUrlService)
                .getSearchEngineUrlFromTemplateUrl("bing");

        SearchEngineAdapter adapter = createAdapterWithMockIconDependencies();
        adapter.start();

        View view = adapter.getView(0, null, new FrameLayout(mContext));
        ImageView logoView = view.findViewById(R.id.logo);
        var placeholderDrawable = logoView.getDrawable();

        verify(mMockSearchEngineAssets)
                .retrieveFavicon(
                        eq(mTemplateUrlService), eq(p1), anyInt(), mIconCallbackCaptor.capture());

        adapter.stop();
        verify(mMockSearchEngineAssets).destroy();
        verify(mMockLargeIconBridge).destroy();

        Bitmap lateBitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888);
        mIconCallbackCaptor.getValue().onResult(SearchEngineIcon.fromBitmap(lateBitmap));
        assertSame(placeholderDrawable, logoView.getDrawable());
    }

    @Test
    public void getView_afterStop_doesNotRecreateSearchEngineAssetsOrFetch() {
        TemplateUrl p1 = buildMockTemplateUrl("bing", 1);
        doReturn(true).when(mTemplateUrlService).isLoaded();
        doReturn(new ArrayList<>(List.of(p1))).when(mTemplateUrlService).getTemplateUrls();
        lenient().doReturn(p1).when(mTemplateUrlService).getTemplateUrlForKeyword("bing");
        doReturn("https://www.bing.com/")
                .when(mTemplateUrlService)
                .getSearchEngineUrlFromTemplateUrl("bing");

        int[] createAssetsCount = {0};
        SearchEngineAdapter adapter =
                new SearchEngineAdapter(mContext, mProfile, /* siteSearchClickHandler= */ null) {
                    @Override
                    LargeIconBridge createLargeIconBridge() {
                        return mMockLargeIconBridge;
                    }

                    @Override
                    SearchEngineAssets createSearchEngineAssets() {
                        createAssetsCount[0]++;
                        return mMockSearchEngineAssets;
                    }
                };
        adapter.start();
        assertEquals(1, createAssetsCount[0]);

        adapter.stop();
        verify(mMockSearchEngineAssets).destroy();

        View view = adapter.getView(0, null, new FrameLayout(mContext));
        ImageView logoView = view.findViewById(R.id.logo);
        assertEquals(
                R.drawable.ic_globe_48dp, shadowOf(logoView.getDrawable()).getCreatedFromResId());
        assertEquals(1, createAssetsCount[0]);
        verify(mMockSearchEngineAssets, never()).retrieveFavicon(any(), any(), anyInt(), any());
        verify(mMockLargeIconBridge, never())
                .getLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
                        any(), anyBoolean(), any(), any());
    }
}
