// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.site_settings;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isDialog;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static com.google.common.truth.Truth.assertThat;

import static org.hamcrest.CoreMatchers.containsString;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.graphics.drawable.Drawable;
import android.graphics.drawable.RippleDrawable;
import android.view.View;

import androidx.preference.Preference;
import androidx.preference.PreferenceCategory;
import androidx.preference.PreferenceFragmentCompat;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.filters.SmallTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.settings.SettingsActivity;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.site_settings.AllSiteSettings;
import org.chromium.components.browser_ui.site_settings.ContentSettingException;
import org.chromium.components.browser_ui.site_settings.CookiesInfo;
import org.chromium.components.browser_ui.site_settings.GroupedWebsitesSettings;
import org.chromium.components.browser_ui.site_settings.SingleWebsiteSettings;
import org.chromium.components.browser_ui.site_settings.SiteSettingsCategory;
import org.chromium.components.browser_ui.site_settings.Website;
import org.chromium.components.browser_ui.site_settings.WebsiteAddress;
import org.chromium.components.browser_ui.site_settings.WebsiteGroup;
import org.chromium.components.browser_ui.site_settings.WebsitePreferenceBridge;
import org.chromium.components.browser_ui.widget.containment.ContainerStyle;
import org.chromium.components.browser_ui.widget.containment.ContainmentItemDecoration;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.content_settings.ProviderType;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.ui.test.util.RenderTestRule;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.util.Arrays;
import java.util.concurrent.TimeoutException;

@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(AllSiteSettingsTest.TEST_BATCH_NAME)
// TODO(https://crbug.com/464015936): these tests could be flaky because of AnimatedProgressBar.
@DisableFeatures({ChromeFeatureList.ANDROID_ANIMATED_PROGRESS_BAR_IN_BROWSER})
public class AllSiteSettingsTest {
    public static final String TEST_BATCH_NAME = "AllSiteSettingsTest";
    private static final String A_GITHUB_IO = "a.github.io";
    private static final String B_GITHUB_IO = "b.github.io";
    private static final int RENDER_TEST_REVISION = 1;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public RenderTestRule mRenderTestRule =
            RenderTestRule.Builder.withPublicCorpus()
                    .setRevision(RENDER_TEST_REVISION)
                    .setBugComponent(Component.UI_BROWSER_MOBILE_SETTINGS)
                    .build();

    @Rule
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    private BrowserContextHandle getBrowserContextHandle() {
        return mActivityTestRule.getProfile(/* incognito= */ false);
    }

    @Before
    public void setUp() throws TimeoutException {
        mActivityTestRule.startOnBlankPage();
        SiteSettingsTestUtils.cleanUpCookiesAndPermissions(
                mActivityTestRule.getProfile(/* incognito= */ false));
    }

    @Test
    @SmallTest
    @Feature({"Preferences", "RenderTest"})
    public void testAllSitesViewEmpty() throws Exception {
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startAllSitesSettings(SiteSettingsCategory.Type.ALL_SITES);
        waitForView(withText(containsString("Delete browsing")));
        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PreferenceFragmentCompat preferenceFragment =
                                    (PreferenceFragmentCompat) settingsActivity.getMainFragment();
                            return preferenceFragment.getView();
                        });
        ChromeRenderTestRule.sanitize(view);
        mRenderTestRule.render(view, "site_settings_all_sites_empty");
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @Feature({"Preferences", "RenderTest"})
    public void testAllSitesViewSingleDomain() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridge.setContentSettingCustomScope(
                            getBrowserContextHandle(),
                            ContentSettingsType.COOKIES,
                            "google.com",
                            "*",
                            ContentSetting.ALLOW);
                });

        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startAllSitesSettings(SiteSettingsCategory.Type.ALL_SITES);
        waitForView(withText(containsString("Delete browsing")));
        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PreferenceFragmentCompat preferenceFragment =
                                    (PreferenceFragmentCompat) settingsActivity.getMainFragment();
                            return preferenceFragment.getView();
                        });
        ChromeRenderTestRule.sanitize(view);
        mRenderTestRule.render(view, "site_settings_all_sites_single_domain");
        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @Feature({"Preferences"})
    public void testAllSitesUsePublicSuffixList() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridge.setContentSettingCustomScope(
                            getBrowserContextHandle(),
                            ContentSettingsType.COOKIES,
                            A_GITHUB_IO,
                            "*",
                            ContentSetting.ALLOW);
                    WebsitePreferenceBridge.setContentSettingCustomScope(
                            getBrowserContextHandle(),
                            ContentSettingsType.COOKIES,
                            B_GITHUB_IO,
                            "*",
                            ContentSetting.ALLOW);
                });

        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startAllSitesSettings(SiteSettingsCategory.Type.ALL_SITES);
        waitForView(withText(containsString("Delete browsing")));
        onView(withText(A_GITHUB_IO)).check(matches(isDisplayed()));
        onView(withText(B_GITHUB_IO)).check(matches(isDisplayed()));

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @Feature({"Preferences"})
    public void testAllSitesContainmentBackgroundOnInitialLoad() throws Exception {
        // Pre-populate cookie permissions for test origins before opening the settings screen
        // to simulate a user visiting sites before inspecting All Sites settings.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridge.setContentSettingCustomScope(
                            getBrowserContextHandle(),
                            ContentSettingsType.COOKIES,
                            A_GITHUB_IO,
                            "*",
                            ContentSetting.ALLOW);
                    WebsitePreferenceBridge.setContentSettingCustomScope(
                            getBrowserContextHandle(),
                            ContentSettingsType.COOKIES,
                            B_GITHUB_IO,
                            "*",
                            ContentSetting.ALLOW);
                });

        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startAllSitesSettings(SiteSettingsCategory.Type.ALL_SITES);
        waitForView(withText(containsString("Delete browsing")));
        onView(withText(A_GITHUB_IO)).check(matches(isDisplayed()));
        onView(withText(B_GITHUB_IO)).check(matches(isDisplayed()));

        // Verify that the RecyclerView has ContainmentItemDecoration attached and that all
        // populated child preference views have a valid container style and card background
        // drawable applied. Asynchronous preference loading must synchronize with the layout
        // pass so child views are not left with unstyled or default transparent backgrounds.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PreferenceFragmentCompat preferenceFragment =
                            (PreferenceFragmentCompat) settingsActivity.getMainFragment();
                    RecyclerView listView = preferenceFragment.getListView();
                    assertThat(listView).isNotNull();

                    ContainmentItemDecoration containmentDecoration = null;
                    for (int i = 0; i < listView.getItemDecorationCount(); i++) {
                        if (listView.getItemDecorationAt(i)
                                instanceof ContainmentItemDecoration itemDecoration) {
                            containmentDecoration = itemDecoration;
                            break;
                        }
                    }
                    assertThat(containmentDecoration).isNotNull();

                    assertThat(listView.getChildCount()).isGreaterThan(0);
                    for (int i = 0; i < listView.getChildCount(); i++) {
                        View child = listView.getChildAt(i);
                        int adapterPos = listView.getChildAdapterPosition(child);
                        assertThat(adapterPos).isNotEqualTo(RecyclerView.NO_POSITION);

                        ContainerStyle style = containmentDecoration.getContainerStyle(adapterPos);
                        assertThat(style).isNotNull();
                        assertThat(style).isNotEqualTo(ContainerStyle.EMPTY);

                        Drawable background = child.getBackground();
                        assertThat(background).isNotNull();
                        assertThat(background).isInstanceOf(RippleDrawable.class);
                    }
                });

        settingsActivity.finish();
    }

    @Test
    @SmallTest
    @Feature({"Preferences"})
    public void testGroupedWebsitesDeleteIndividualSitesRefreshesAndFinishes() {
        String originA = "https://a.example.com";
        String originB = "https://b.example.com";
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridge.setContentSettingCustomScope(
                            getBrowserContextHandle(),
                            ContentSettingsType.COOKIES,
                            originA,
                            "*",
                            ContentSetting.ALLOW);
                    WebsitePreferenceBridge.setContentSettingCustomScope(
                            getBrowserContextHandle(),
                            ContentSettingsType.COOKIES,
                            originB,
                            "*",
                            ContentSetting.ALLOW);
                });

        Website siteA = new Website(WebsiteAddress.create(originA), null);
        siteA.setContentSettingException(
                ContentSettingsType.COOKIES,
                new ContentSettingException(
                        ContentSettingsType.COOKIES,
                        originA,
                        ContentSetting.ALLOW,
                        ProviderType.PREF_PROVIDER,
                        /* isEmbargoed= */ false));
        siteA.setCookiesInfo(new CookiesInfo(3));

        Website siteB = new Website(WebsiteAddress.create(originB), null);
        siteB.setContentSettingException(
                ContentSettingsType.COOKIES,
                new ContentSettingException(
                        ContentSettingsType.COOKIES,
                        originB,
                        ContentSetting.ALLOW,
                        ProviderType.PREF_PROVIDER,
                        /* isEmbargoed= */ false));

        WebsiteGroup group = new WebsiteGroup("example.com", Arrays.asList(siteA, siteB));
        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startGroupedWebsitesPreferences(group);

        // Baseline: both origins and the group clear-data preference are shown.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    GroupedWebsitesSettings fragment =
                            (GroupedWebsitesSettings) settingsActivity.getMainFragment();
                    Preference clearDataPref =
                            fragment.findPreference(GroupedWebsitesSettings.PREF_CLEAR_DATA);
                    assertThat(clearDataPref).isNotNull();
                    PreferenceCategory sitesCategory =
                            fragment.findPreference(GroupedWebsitesSettings.PREF_SITES_IN_GROUP);
                    assertThat(sitesCategory.getPreferenceCount()).isEqualTo(2);
                });

        // Delete the first origin via its row delete icon.
        String deleteSiteADesc =
                settingsActivity.getString(
                        R.string.webstorage_delete_data_content_description,
                        siteA.getTitleForPreferenceRow());
        onView(withContentDescription(deleteSiteADesc)).perform(click());
        onView(withText(R.string.website_reset)).inRoot(isDialog()).perform(click());

        // Refreshing the group should drop the stale clear-data row and keep only siteB.
        CriteriaHelper.pollUiThread(
                () -> {
                    GroupedWebsitesSettings fragment =
                            (GroupedWebsitesSettings) settingsActivity.getMainFragment();
                    PreferenceCategory sitesCategory =
                            fragment.findPreference(GroupedWebsitesSettings.PREF_SITES_IN_GROUP);
                    return fragment.findPreference(GroupedWebsitesSettings.PREF_CLEAR_DATA) == null
                            && sitesCategory != null
                            && sitesCategory.getPreferenceCount() == 1;
                });

        // Delete the last remaining origin in the group.
        String deleteSiteBDesc =
                settingsActivity.getString(
                        R.string.webstorage_delete_data_content_description,
                        siteB.getTitleForPreferenceRow());
        onView(withContentDescription(deleteSiteBDesc)).perform(click());
        onView(withText(R.string.website_reset)).inRoot(isDialog()).perform(click());

        // GroupedWebsitesSettings should finish instead of staying open with an empty group.
        CriteriaHelper.pollUiThread(
                () ->
                        settingsActivity.isFinishing()
                                || settingsActivity.isDestroyed()
                                || !(settingsActivity.getMainFragment()
                                        instanceof GroupedWebsitesSettings));

        if (!settingsActivity.isFinishing() && !settingsActivity.isDestroyed()) {
            settingsActivity.finish();
        }
    }

    @Test
    @SmallTest
    @Feature({"Preferences"})
    public void testDataStoredClickOpensSiteWithPermissions() throws Exception {
        final String storageUrl =
                mActivityTestRule
                        .getTestServer()
                        .getURL("/chrome/test/data/android/storage_persistance.html");
        final String origin =
                WebsiteAddress.create(mActivityTestRule.getTestServer().getURL("/")).getOrigin();

        mActivityTestRule.loadUrl(storageUrl + "#clear");
        mActivityTestRule.runJavaScriptCodeInCurrentTab("setStorage()");
        assertThat(mActivityTestRule.runJavaScriptCodeInCurrentTab("hasAllStorage()"))
                .isEqualTo("true");
        mActivityTestRule.loadUrl("about:blank");

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebsitePreferenceBridge.setContentSettingCustomScope(
                            getBrowserContextHandle(),
                            ContentSettingsType.JAVASCRIPT,
                            origin,
                            "*",
                            ContentSetting.BLOCK);
                });

        SettingsActivity settingsActivity =
                SiteSettingsTestUtils.startAllSitesSettings(SiteSettingsCategory.Type.USE_STORAGE);
        waitForView(withText(containsString("127.0.0.1")));

        // Baseline: AllSiteSettings is active for USE_STORAGE before clicking the site row.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertThat(settingsActivity.getMainFragment())
                            .isInstanceOf(AllSiteSettings.class);
                });

        onView(withText(containsString("127.0.0.1"))).perform(click());

        // SingleWebsiteSettings must fetch full site permissions instead of reusing the
        // storage-only Website object, so the JavaScript permission row is displayed.
        String javascriptPrefKey =
                SingleWebsiteSettings.getPreferenceKey(ContentSettingsType.JAVASCRIPT);
        CriteriaHelper.pollUiThread(
                () -> {
                    if (!(settingsActivity.getMainFragment()
                            instanceof SingleWebsiteSettings fragment)) {
                        return false;
                    }
                    return fragment.findPreference(SingleWebsiteSettings.PREF_RESET_SITE) != null
                            && fragment.findPreference(javascriptPrefKey) != null;
                });

        settingsActivity.finish();
    }
}
