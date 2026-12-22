// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.searchwidget;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.app.SearchManager;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxLoadUrlParams;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.IntentOrigin;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.ResolutionType;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.SearchType;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.content_public.common.ResourceRequestBody;
import org.chromium.ui.base.PageTransition;
import org.chromium.url.GURL;

import java.util.List;
import java.util.Map;

@RunWith(BaseRobolectricTestRunner.class)
public class SearchActivityUtilsUnitTest {
    // Placeholder Activity class that guarantees the PackageName is valid for IntentUtils.
    private static class TestActivity extends Activity {}

    private static final GURL GOOD_URL = new GURL("https://abc.xyz");
    private static final GURL EMPTY_URL = GURL.emptyGURL();
    private static final OmniboxLoadUrlParams LOAD_URL_PARAMS_NULL_URL =
            new OmniboxLoadUrlParams.Builder(null, PageTransition.TYPED).build();
    private static final OmniboxLoadUrlParams LOAD_URL_PARAMS_INVALID_URL =
            new OmniboxLoadUrlParams.Builder("http://abc:def:ghi", PageTransition.TYPED).build();
    private static final ComponentName COMPONENT_TRUSTED =
            new ComponentName(ContextUtils.getApplicationContext(), SearchActivity.class);
    private static final ComponentName COMPONENT_UNTRUSTED =
            new ComponentName("com.some.package", "com.some.package.test.Activity");

    private final Activity mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
    private final SearchActivityClientImpl mClient =
            new SearchActivityClientImpl(mActivity, IntentOrigin.HUB);

    public @Rule MockitoRule mMockitoRule = MockitoJUnit.rule();
    private @Mock ResourceRequestBody.Natives mResourceRequestBodyJni;
    private @Mock TabModelSelector mTabModelSelector;
    private @Mock TabModel mTabModel;
    private @Mock Tab mTab;
    private final TestProfile mProfile = TestProfile.createRegular("Default");
    private final TestProfile mIncognitoProfile = TestProfile.createIncognito(mProfile);
    private final TestProfile mSecondaryProfile = TestProfile.createRegular("Profile 1");
    private final TestProfile mSecondaryIncognitoProfile =
            TestProfile.createIncognito(mSecondaryProfile);

    @Before
    public void setUp() {
        ResourceRequestBody.setNativesForTesting(mResourceRequestBodyJni);
        doAnswer(i -> i.getArgument(0))
                .when(mResourceRequestBodyJni)
                .createResourceRequestBodyFromBytes(any());
        when(mTabModel.getProfile()).thenReturn(mProfile);
    }

    private OmniboxLoadUrlParams.Builder getLoadUrlParamsBuilder() {
        return new OmniboxLoadUrlParams.Builder("https://abc.xyz", PageTransition.TYPED);
    }

    private Intent buildWebSearchIntent(String query) {
        return new Intent(Intent.ACTION_WEB_SEARCH).putExtra(SearchManager.QUERY, query);
    }

    @Test
    public void getIntentOrigin_webSearch() {
        Intent intent = buildWebSearchIntent("query");
        intent.putExtra(SearchActivityExtras.EXTRA_ORIGIN, IntentOrigin.LAUNCHER);
        assertEquals(IntentOrigin.WEB_SEARCH, SearchActivityUtils.getIntentOrigin(intent));
    }

    @Test
    public void getIntentOrigin_trustedIntent() {
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(EMPTY_URL).build());

        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        assertEquals(IntentOrigin.HUB, SearchActivityUtils.getIntentOrigin(intent));
    }

    @Test
    public void getIntentOrigin_untrustedIntent() {
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(EMPTY_URL).build());

        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertEquals(IntentOrigin.UNKNOWN, SearchActivityUtils.getIntentOrigin(intent));
    }

    @Test
    public void getIntentSearchType_webSearch() {
        Intent intent = buildWebSearchIntent("query");
        intent.putExtra(SearchActivityExtras.EXTRA_SEARCH_TYPE, SearchType.LENS);
        assertEquals(SearchType.TEXT, SearchActivityUtils.getIntentSearchType(intent));
    }

    @Test
    public void getIntentSearchType_trustedIntent() {
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(EMPTY_URL).build());

        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        assertEquals(IntentOrigin.HUB, SearchActivityUtils.getIntentOrigin(intent));

        // Invalid variants
        intent.setAction(null);
        assertEquals(SearchType.TEXT, SearchActivityUtils.getIntentSearchType(intent));

        intent.setAction("abcd");
        assertEquals(SearchType.TEXT, SearchActivityUtils.getIntentSearchType(intent));
    }

    @Test
    public void getIntentSearchType_untrustedIntent() {
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(EMPTY_URL).build());

        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertEquals(SearchType.TEXT, SearchActivityUtils.getIntentSearchType(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void getIntentRequestType_trustedIntent() {
        var intent =
                mClient.newIntentBuilder().setRequestType(AutocompleteRequestType.AI_MODE).build();
        assertEquals(
                AutocompleteRequestType.AI_MODE, SearchActivityUtils.getIntentRequestType(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void getIntentRequestType_untrustedIntent() {
        var intent =
                mClient.newIntentBuilder().setRequestType(AutocompleteRequestType.AI_MODE).build();
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertEquals(
                AutocompleteRequestType.SEARCH, SearchActivityUtils.getIntentRequestType(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void getIntentRequestType_webSearch() {
        Intent intent = buildWebSearchIntent("query");
        intent.putExtra(SearchActivityExtras.EXTRA_REQUEST_TYPE, AutocompleteRequestType.AI_MODE);
        assertEquals(
                AutocompleteRequestType.SEARCH, SearchActivityUtils.getIntentRequestType(intent));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void getIntentRequestType_featureDisabled() {
        var intent =
                mClient.newIntentBuilder().setRequestType(AutocompleteRequestType.AI_MODE).build();
        assertEquals(
                AutocompleteRequestType.SEARCH, SearchActivityUtils.getIntentRequestType(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void getIntentSession_trustedIntent() {
        var intent =
                mClient.newIntentBuilder()
                        .setSearchType(SearchType.VOICE)
                        .setRequestType(AutocompleteRequestType.AI_MODE)
                        .build();
        intent.putExtra(SearchManager.QUERY, "query");

        SearchActivitySession session = SearchActivityUtils.getIntentSession(intent);
        assertEquals(IntentOrigin.HUB, session.intentOrigin);
        assertEquals(SearchType.VOICE, session.searchType);
        assertEquals(AutocompleteRequestType.AI_MODE, session.requestType);
        assertEquals("query", session.query);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void getIntentSession_untrustedIntent() {
        var intent =
                mClient.newIntentBuilder()
                        .setSearchType(SearchType.VOICE)
                        .setRequestType(AutocompleteRequestType.AI_MODE)
                        .build();
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);

        SearchActivitySession session = SearchActivityUtils.getIntentSession(intent);
        assertEquals(IntentOrigin.UNKNOWN, session.intentOrigin);
        assertEquals(SearchType.TEXT, session.searchType);
        assertEquals(AutocompleteRequestType.SEARCH, session.requestType);
        assertNull(session.query);
    }

    @Test
    public void getIntentResolutionType_webSearch() {
        Intent intent = buildWebSearchIntent("query");
        intent.putExtra(SearchActivityExtras.EXTRA_RESOLUTION_TYPE, ResolutionType.SEND_TO_CALLER);
        assertEquals(ResolutionType.OPEN_IN_CHROME, SearchActivityUtils.getResolutionType(intent));
    }

    @Test
    public void getResoultionType_trustedIntent() {
        // Generate intent used for testing.
        mClient.requestOmniboxForResult(
                mClient.newIntentBuilder()
                        .setPageUrl(EMPTY_URL)
                        .setResolutionType(ResolutionType.SEND_TO_CALLER)
                        .build());
        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;

        // Want Activity Result
        assertEquals(
                ResolutionType.SEND_TO_CALLER,
                intent.getIntExtra(SearchActivityExtras.EXTRA_RESOLUTION_TYPE, ~0));
        assertEquals(ResolutionType.SEND_TO_CALLER, SearchActivityUtils.getResolutionType(intent));

        // Want Intent Dispatch
        intent.putExtra(SearchActivityExtras.EXTRA_RESOLUTION_TYPE, ResolutionType.OPEN_IN_CHROME);
        assertEquals(ResolutionType.OPEN_IN_CHROME, SearchActivityUtils.getResolutionType(intent));

        // Unspecified
        intent.removeExtra(SearchActivityExtras.EXTRA_RESOLUTION_TYPE);
        assertEquals(ResolutionType.OPEN_IN_CHROME, SearchActivityUtils.getResolutionType(intent));
    }

    @Test
    public void getResoultionType_untrustedIntent() {
        // Generate intent used for testing.
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(EMPTY_URL).build());
        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);

        // Want Activity Result
        assertEquals(
                ResolutionType.OPEN_IN_CHROME,
                intent.getIntExtra(SearchActivityExtras.EXTRA_RESOLUTION_TYPE, ~0));
        assertEquals(ResolutionType.OPEN_IN_CHROME, SearchActivityUtils.getResolutionType(intent));

        // Want Intent Dispatch
        intent.putExtra(SearchActivityExtras.EXTRA_RESOLUTION_TYPE, ResolutionType.OPEN_IN_CHROME);
        assertEquals(ResolutionType.OPEN_IN_CHROME, SearchActivityUtils.getResolutionType(intent));

        // Unspecified
        intent.removeExtra(SearchActivityExtras.EXTRA_RESOLUTION_TYPE);
        assertEquals(ResolutionType.OPEN_IN_CHROME, SearchActivityUtils.getResolutionType(intent));
    }

    @Test
    public void getIntentIncognitoStatus_webSearch() {
        Intent intent = buildWebSearchIntent("query");
        intent.putExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, true);
        assertFalse(SearchActivityUtils.getIntentIncognitoStatus(intent));
    }

    @Test
    public void getIntentIncognitoStatus_trustedIntent() {
        // Generate intent used for testing.
        mClient.requestOmniboxForResult(
                mClient.newIntentBuilder().setPageUrl(EMPTY_URL).setIncognito(true).build());
        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;

        // Want incognito.
        assertTrue(intent.getBooleanExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, false));
        assertTrue(SearchActivityUtils.getIntentIncognitoStatus(intent));

        // Want regular.
        intent.putExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, false);
        assertFalse(SearchActivityUtils.getIntentIncognitoStatus(intent));

        // Unspecified
        intent.removeExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO);
        assertFalse(SearchActivityUtils.getIntentIncognitoStatus(intent));
    }

    @Test
    public void getIntentIncognitoStatus_untrustedIntent() {
        // Generate intent used for testing.
        mClient.requestOmniboxForResult(
                mClient.newIntentBuilder().setPageUrl(EMPTY_URL).setIncognito(true).build());
        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);

        // Want incognito.
        assertTrue(intent.getBooleanExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, false));
        assertFalse(SearchActivityUtils.getIntentIncognitoStatus(intent));

        // Want regular.
        intent.putExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO, false);
        assertFalse(SearchActivityUtils.getIntentIncognitoStatus(intent));

        // Unspecified
        intent.removeExtra(SearchActivityExtras.EXTRA_IS_INCOGNITO);
        assertFalse(SearchActivityUtils.getIntentIncognitoStatus(intent));
    }

    @Test
    public void getIntentOriginWindow() {
        var intent = mClient.newIntentBuilder().build();
        intent.putExtra(SearchActivityExtras.EXTRA_ORIGINATING_WINDOW_ID, 3);
        assertEquals(3, SearchActivityUtils.getIntentOriginWindow(intent));

        // The window ID must not be honored on untrusted intents.
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertEquals(
                TabWindowManager.INVALID_WINDOW_ID,
                SearchActivityUtils.getIntentOriginWindow(intent));
    }

    @Test
    public void getIntentUrl_webSearch() {
        Intent intent = buildWebSearchIntent("query");
        intent.putExtra(SearchActivityExtras.EXTRA_CURRENT_URL, "https://abc.xyz");
        assertNull(SearchActivityUtils.getIntentUrl(intent));
    }

    @Test
    public void getIntentUrl_forNullUrl() {
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(null).build());
        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        assertNull(SearchActivityUtils.getIntentUrl(intent));
        // Remove trust
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertNull(SearchActivityUtils.getIntentUrl(intent));
    }

    @Test
    public void getIntentUrl_forEmptyUrl() {
        mClient.requestOmniboxForResult(
                mClient.newIntentBuilder().setPageUrl(GURL.emptyGURL()).build());
        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        assertNull(SearchActivityUtils.getIntentUrl(intent));
        // Remove trust
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertNull(SearchActivityUtils.getIntentUrl(intent));
    }

    @Test
    public void getIntentUrl_forInvalidUrl() {
        mClient.requestOmniboxForResult(
                mClient.newIntentBuilder().setPageUrl(new GURL("abcd")).build());
        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        assertNull(SearchActivityUtils.getIntentUrl(intent));
        // Remove trust
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertNull(SearchActivityUtils.getIntentUrl(intent));
    }

    @Test
    public void getIntentUrl_forValidUrl() {
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(GOOD_URL).build());
        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        assertEquals("https://abc.xyz/", SearchActivityUtils.getIntentUrl(intent).getSpec());
        // Remove trust
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertNull(SearchActivityUtils.getIntentUrl(intent));
    }

    @Test
    public void getIntentReferrer_webSearch() {
        Intent intent = buildWebSearchIntent("query");
        intent.putExtra(SearchActivityExtras.EXTRA_REFERRER, "com.package.name");
        assertNull(SearchActivityUtils.getReferrer(intent));
    }

    @Test
    public void getIntentReferrer_emptyPackageName() {
        mClient.requestOmniboxForResult(
                mClient.newIntentBuilder().setPageUrl(GOOD_URL).setReferrer("").build());

        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        assertEquals(IntentOrigin.HUB, SearchActivityUtils.getIntentOrigin(intent));
        assertNull(SearchActivityUtils.getReferrer(intent));

        // Remove trust
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertNull(SearchActivityUtils.getReferrer(intent));
    }

    @Test
    public void getIntentReferrer_nullPackageName() {
        mClient.requestOmniboxForResult(
                mClient.newIntentBuilder().setPageUrl(GOOD_URL).setReferrer(null).build());

        var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
        assertEquals(IntentOrigin.HUB, SearchActivityUtils.getIntentOrigin(intent));
        assertNull(SearchActivityUtils.getReferrer(intent));

        // Remove trust
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
        assertNull(SearchActivityUtils.getReferrer(intent));
    }

    @Test
    public void getIntentReferrer_validPackageName() {
        var cases = List.of("ab", "a.b", "a-b", "0.9", "a.0", "k-9", "A_Z", "ABC123");

        for (var testCase : cases) {
            mClient.requestOmniboxForResult(
                    mClient.newIntentBuilder().setPageUrl(GOOD_URL).setReferrer(testCase).build());
            var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
            assertEquals(testCase, SearchActivityUtils.getReferrer(intent));
            // Remove trust
            intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);
            assertNull(SearchActivityUtils.getReferrer(intent));
        }
    }

    @Test
    public void getIntentReferrer_invalidPackageName() {
        var cases = List.of("a", "a.", ".a", "a&b", "a?b", "a+b", "a$b", "a_");

        for (var testCase : cases) {
            mClient.requestOmniboxForResult(
                    mClient.newIntentBuilder().setPageUrl(GOOD_URL).setReferrer(testCase).build());
            var intent = Shadows.shadowOf(mActivity).getNextStartedActivityForResult().intent;
            // Referrer will likely be stripped by the Client part...
            assertNull(IntentUtils.safeGetStringExtra(intent, SearchActivityExtras.EXTRA_REFERRER));

            // ... so let's simulate scenario where it's a custom origin:
            intent.putExtra(SearchActivityExtras.EXTRA_REFERRER, testCase);
            assertNull(SearchActivityUtils.getReferrer(intent));
        }
    }

    @Test
    public void resolveOmniboxRequestForResult_successfulResolutionForValidGURL() {
        // Simulate environment where we received an intent from self.
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));

        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        assertEquals("https://abc.xyz/", intent.getDataString());
        assertEquals(Activity.RESULT_OK, Shadows.shadowOf(mActivity).getResultCode());
    }

    @Test
    public void resolveOmniboxRequestForResult_noTrustedExtrasWithUnexpectedCallingPackage() {
        // An unlikely scenario where the caller somehow managed to pass a valid trusted token.
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingPackage("com.abc.xyz");

        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        assertNull(intent);

        // Respectfully tell the caller we have nothing else to share.
        assertEquals(Activity.RESULT_CANCELED, Shadows.shadowOf(mActivity).getResultCode());
    }

    @Test
    public void resolveOmniboxRequestForResult_canceledResolutionForNullOrInvalidGURLs() {
        var activity = Shadows.shadowOf(mActivity);

        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, null);
        assertEquals(Activity.RESULT_CANCELED, activity.getResultCode());

        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, LOAD_URL_PARAMS_NULL_URL);
        assertEquals(Activity.RESULT_CANCELED, activity.getResultCode());

        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, LOAD_URL_PARAMS_INVALID_URL);
        assertEquals(Activity.RESULT_CANCELED, activity.getResultCode());
    }

    @Test
    public void getIntentQuery_webSearch() {
        Intent intent = buildWebSearchIntent("query");
        assertEquals("query", SearchActivityUtils.getIntentQuery(intent));
    }

    @Test
    public void getIntentQuery_noQuery() {
        var intent = new Intent();
        assertNull(SearchActivityUtils.getIntentQuery(intent));
    }

    @Test
    public void getIntentQuery_nullQuery() {
        var intent = new Intent();
        intent.putExtra(SearchManager.QUERY, (String) null);
        assertNull(SearchActivityUtils.getIntentQuery(intent));
    }

    @Test
    public void getIntentQuery_invalidQuery() {
        var intent = new Intent();
        intent.putExtra(SearchManager.QUERY, true);
        assertNull(SearchActivityUtils.getIntentQuery(intent));
    }

    @Test
    public void getIntentQuery_emptyQuery() {
        var intent = new Intent();
        intent.putExtra(SearchManager.QUERY, "");
        assertEquals("", SearchActivityUtils.getIntentQuery(intent));
    }

    @Test
    public void getIntentQuery_withQuery() {
        var intent = new Intent();
        intent.putExtra(SearchManager.QUERY, "query");
        assertEquals("query", SearchActivityUtils.getIntentQuery(intent));
    }

    @Test
    public void createLoadUrlIntent_nullParams() {
        Intent intent = SearchActivityUtils.createLoadUrlIntent(COMPONENT_TRUSTED, null);
        assertNotNull(intent);
        assertNull(intent.getData());
    }

    @Test
    public void createLoadUrlIntent_nullUrl() {
        Intent intent =
                SearchActivityUtils.createLoadUrlIntent(
                        COMPONENT_TRUSTED, LOAD_URL_PARAMS_NULL_URL);
        assertNotNull(intent);
        assertNull(intent.getData());
    }

    @Test
    public void createLoadUrlIntent_invalidUrl() {
        Intent intent =
                SearchActivityUtils.createLoadUrlIntent(
                        COMPONENT_TRUSTED, LOAD_URL_PARAMS_INVALID_URL);
        assertNotNull(intent);
        assertNull(intent.getData());
    }

    @Test
    public void createLoadUrlIntent_untrustedRecipient() {
        Intent intent =
                SearchActivityUtils.createLoadUrlIntent(
                        COMPONENT_UNTRUSTED, getLoadUrlParamsBuilder().build());
        assertNull(intent);
    }

    @Test
    public void createLoadUrlIntent_simpleParams() {
        Intent intent =
                SearchActivityUtils.createLoadUrlIntent(
                        COMPONENT_TRUSTED, getLoadUrlParamsBuilder().build());
        assertNotNull(intent);

        assertEquals(Uri.parse("https://abc.xyz/"), intent.getData());
        assertTrue(intent.getBooleanExtra(SearchActivity.EXTRA_FROM_SEARCH_ACTIVITY, false));
        assertEquals(COMPONENT_TRUSTED.getClassName(), intent.getComponent().getClassName());
        assertNull(intent.getStringExtra(IntentHandler.EXTRA_POST_DATA_TYPE));
        assertNull(intent.getByteArrayExtra(IntentHandler.EXTRA_POST_DATA));
        assertFalse(intent.hasExtra(IntentHandler.EXTRA_NAVIGATION_INITIATOR));
        assertTrue(intent.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void createLoadUrlIntent_paramsWithNavigationInitiator() {
        var params =
                getLoadUrlParamsBuilder()
                        .setNavigationInitiator(
                                ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE)
                        .build();
        Intent intent = SearchActivityUtils.createLoadUrlIntent(COMPONENT_TRUSTED, params);
        assertNotNull(intent);

        assertEquals(
                ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE,
                intent.getIntExtra(IntentHandler.EXTRA_NAVIGATION_INITIATOR, -1));
        assertTrue(intent.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void createLoadUrlIntent_paramsWithNullPostData() {
        var params =
                getLoadUrlParamsBuilder()
                        .setPostData(null)
                        .setExtraHeaders(Map.of("Content-Type", "abc"))
                        .build();
        Intent intent = SearchActivityUtils.createLoadUrlIntent(COMPONENT_TRUSTED, params);
        assertNotNull(intent);

        assertEquals(Uri.parse("https://abc.xyz/"), intent.getData());
        assertTrue(intent.getBooleanExtra(SearchActivity.EXTRA_FROM_SEARCH_ACTIVITY, false));
        assertEquals(COMPONENT_TRUSTED.getClassName(), intent.getComponent().getClassName());
        assertNull(intent.getStringExtra(IntentHandler.EXTRA_POST_DATA_TYPE));
        assertNull(intent.getByteArrayExtra(IntentHandler.EXTRA_POST_DATA));
        assertTrue(intent.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void createLoadUrlIntent_paramsWithEmptyPostData() {
        var params =
                getLoadUrlParamsBuilder()
                        .setPostData(new byte[] {})
                        .setExtraHeaders(Map.of("Content-Type", "abc"))
                        .build();
        Intent intent = SearchActivityUtils.createLoadUrlIntent(COMPONENT_TRUSTED, params);
        assertNotNull(intent);

        assertEquals(Uri.parse("https://abc.xyz/"), intent.getData());
        assertTrue(intent.getBooleanExtra(SearchActivity.EXTRA_FROM_SEARCH_ACTIVITY, false));
        assertEquals(COMPONENT_TRUSTED.getClassName(), intent.getComponent().getClassName());
        assertNull(intent.getStringExtra(IntentHandler.EXTRA_POST_DATA_TYPE));
        assertNull(intent.getByteArrayExtra(IntentHandler.EXTRA_POST_DATA));
        assertTrue(intent.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void createLoadUrlIntent_paramsWithNullPostDataType() {
        var params =
                getLoadUrlParamsBuilder()
                        .setPostData(new byte[] {1, 2, 3})
                        .setExtraHeaders(Map.of())
                        .build();
        Intent intent = SearchActivityUtils.createLoadUrlIntent(COMPONENT_TRUSTED, params);
        assertNotNull(intent);

        assertEquals(Uri.parse("https://abc.xyz/"), intent.getData());
        assertTrue(intent.getBooleanExtra(SearchActivity.EXTRA_FROM_SEARCH_ACTIVITY, false));
        assertEquals(COMPONENT_TRUSTED.getClassName(), intent.getComponent().getClassName());
        assertNull(intent.getStringExtra(IntentHandler.EXTRA_POST_DATA_TYPE));
        assertNull(intent.getByteArrayExtra(IntentHandler.EXTRA_POST_DATA));
        assertTrue(intent.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void createLoadUrlIntent_paramsWithEmptyPostDataType() {
        var params =
                getLoadUrlParamsBuilder()
                        .setPostData(new byte[] {1, 2, 3})
                        .setExtraHeaders(Map.of("Content-Type", ""))
                        .build();
        Intent intent = SearchActivityUtils.createLoadUrlIntent(COMPONENT_TRUSTED, params);
        assertNotNull(intent);

        assertEquals(Uri.parse("https://abc.xyz/"), intent.getData());
        assertTrue(intent.getBooleanExtra(SearchActivity.EXTRA_FROM_SEARCH_ACTIVITY, false));
        assertEquals(COMPONENT_TRUSTED.getClassName(), intent.getComponent().getClassName());
        assertNull(intent.getStringExtra(IntentHandler.EXTRA_POST_DATA_TYPE));
        assertNull(intent.getByteArrayExtra(IntentHandler.EXTRA_POST_DATA));
        assertTrue(intent.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void createLoadUrlIntent_paramsWithValidPostDataType() {
        var params =
                getLoadUrlParamsBuilder()
                        .setPostData(new byte[] {1, 2, 3})
                        .setExtraHeaders(Map.of("Content-Type", "test"))
                        .build();
        Intent intent = SearchActivityUtils.createLoadUrlIntent(COMPONENT_TRUSTED, params);
        assertNotNull(intent);

        assertEquals(Uri.parse("https://abc.xyz/"), intent.getData());
        assertTrue(intent.getBooleanExtra(SearchActivity.EXTRA_FROM_SEARCH_ACTIVITY, false));
        assertEquals(COMPONENT_TRUSTED.getClassName(), intent.getComponent().getClassName());
        assertEquals("test", intent.getStringExtra(IntentHandler.EXTRA_POST_DATA_TYPE));
        assertArrayEquals(
                new byte[] {1, 2, 3}, intent.getByteArrayExtra(IntentHandler.EXTRA_POST_DATA));
        assertTrue(intent.hasExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA));
    }

    @Test
    public void createIntentForStartActivity_fromSelf() {
        var intent =
                SearchActivityUtils.createIntentForStartActivity(getLoadUrlParamsBuilder().build());

        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NEW_DOCUMENT,
                intent.getFlags());
        assertEquals(Uri.parse("https://abc.xyz/"), intent.getData());
        assertTrue(intent.getBooleanExtra(SearchActivity.EXTRA_FROM_SEARCH_ACTIVITY, false));
        assertEquals(ChromeLauncherActivity.class.getName(), intent.getComponent().getClassName());
    }

    @Test
    public void bringTabToFront_sameModel() {
        int tabId = 123;
        when(mTab.getId()).thenReturn(tabId);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(mTab);
        when(mTabModel.iterator()).thenReturn(List.of(mTab).iterator());

        TabWindowInfo tabWindowInfo = new TabWindowInfo(1, mTabModelSelector, mTabModel, mTab);
        boolean[] callbackCalled = new boolean[1];

        SearchActivityUtils.bringTabToFront(
                mActivity,
                mTabModelSelector,
                tabWindowInfo,
                GOOD_URL,
                TabSelectionType.FROM_OMNIBOX,
                () -> callbackCalled[0] = true);

        verify(mTabModel).setIndex(0, TabSelectionType.FROM_OMNIBOX);
        assertTrue(callbackCalled[0]);
    }

    @Test
    public void bringTabToFront_sameModel_customSelectionType() {
        int tabId = 123;
        when(mTab.getId()).thenReturn(tabId);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(mTab);
        when(mTabModel.iterator()).thenReturn(List.of(mTab).iterator());

        TabWindowInfo tabWindowInfo = new TabWindowInfo(1, mTabModelSelector, mTabModel, mTab);
        boolean[] callbackCalled = new boolean[1];

        SearchActivityUtils.bringTabToFront(
                mActivity,
                mTabModelSelector,
                tabWindowInfo,
                GOOD_URL,
                TabSelectionType.FROM_USER,
                () -> callbackCalled[0] = true);

        verify(mTabModel).setIndex(0, TabSelectionType.FROM_USER);
        assertTrue(callbackCalled[0]);
    }

    @Test
    public void bringTabToFront_differentModelOrWindow() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        int tabId = 123;
        when(mTab.getId()).thenReturn(tabId);
        TabModel differentModel = mock(TabModel.class);
        when(differentModel.getProfile()).thenReturn(mProfile);
        when(mTabModelSelector.getCurrentModel()).thenReturn(differentModel);

        TabWindowInfo tabWindowInfo = new TabWindowInfo(2, mTabModelSelector, mTabModel, mTab);
        boolean[] callbackCalled = new boolean[1];

        SearchActivityUtils.bringTabToFront(
                mActivity,
                mTabModelSelector,
                tabWindowInfo,
                GOOD_URL,
                TabSelectionType.FROM_OMNIBOX,
                () -> callbackCalled[0] = true);

        Intent intent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertNull(intent.getAction());
        assertEquals("https://abc.xyz/", intent.getDataString());
        assertTrue(callbackCalled[0]);
    }

    private TabModel createMockTabModel(Profile profile, boolean isOffTheRecord) {
        TabModel model = mock(TabModel.class);
        when(model.getProfile()).thenReturn(profile);
        when(model.isOffTheRecord()).thenReturn(isOffTheRecord);
        return model;
    }

    private boolean invokeBringTabToFront(TabModel currentModel, TabModel targetModel) {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        when(mTab.getId()).thenReturn(123);
        when(mTabModelSelector.getCurrentModel()).thenReturn(currentModel);
        TabWindowInfo tabWindowInfo = new TabWindowInfo(2, mTabModelSelector, targetModel, mTab);
        boolean[] callbackCalled = new boolean[1];

        boolean switched =
                SearchActivityUtils.bringTabToFront(
                        mActivity,
                        mTabModelSelector,
                        tabWindowInfo,
                        GOOD_URL,
                        TabSelectionType.FROM_OMNIBOX,
                        () -> callbackCalled[0] = true);
        assertEquals(switched, callbackCalled[0]);
        return switched;
    }

    private void assertBringTabToFrontRejected(TabModel currentModel, TabModel targetModel) {
        assertFalse(invokeBringTabToFront(currentModel, targetModel));
        assertNull(Shadows.shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void bringTabToFront_nullCurrentModel_rejected() {
        assertBringTabToFrontRejected(
                /* currentModel= */ null,
                createMockTabModel(mProfile, /* isOffTheRecord= */ false));
    }

    @Test
    public void bringTabToFront_differentRegularProfile_rejected() {
        assertBringTabToFrontRejected(
                createMockTabModel(mProfile, /* isOffTheRecord= */ false),
                createMockTabModel(mSecondaryProfile, /* isOffTheRecord= */ false));
    }

    @Test
    public void bringTabToFront_differentIncognitoProfile_rejected() {
        assertBringTabToFrontRejected(
                createMockTabModel(mIncognitoProfile, /* isOffTheRecord= */ true),
                createMockTabModel(mSecondaryIncognitoProfile, /* isOffTheRecord= */ true));
    }

    @Test
    public void bringTabToFront_crossOtrBoundary_rejected() {
        assertBringTabToFrontRejected(
                createMockTabModel(mProfile, /* isOffTheRecord= */ false),
                createMockTabModel(mIncognitoProfile, /* isOffTheRecord= */ true));
    }

    @Test
    public void bringTabToFront_nullProfileTargetIncognitoModel_rejected() {
        assertBringTabToFrontRejected(
                createMockTabModel(mIncognitoProfile, /* isOffTheRecord= */ true),
                createMockTabModel(/* profile= */ null, /* isOffTheRecord= */ true));
    }

    @Test
    public void bringTabToFront_nullProfileCurrentIncognitoModel_matchesSameProfileOtherWindow() {
        when(mTabModelSelector.getProfile(/* offTheRecord= */ false)).thenReturn(mProfile);
        when(mTabModelSelector.getProfile(/* offTheRecord= */ true)).thenReturn(mIncognitoProfile);
        assertTrue(
                invokeBringTabToFront(
                        createMockTabModel(/* profile= */ null, /* isOffTheRecord= */ true),
                        createMockTabModel(mIncognitoProfile, /* isOffTheRecord= */ true)));

        Intent intent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals("https://abc.xyz/", intent.getDataString());
    }

    @Test
    public void bringTabToFront_nullProfileCurrentIncognitoModel_rejectsOtherProfileIncognito() {
        when(mTabModelSelector.getProfile(/* offTheRecord= */ false)).thenReturn(mProfile);
        when(mTabModelSelector.getProfile(/* offTheRecord= */ true)).thenReturn(mIncognitoProfile);
        assertBringTabToFrontRejected(
                createMockTabModel(/* profile= */ null, /* isOffTheRecord= */ true),
                createMockTabModel(mSecondaryIncognitoProfile, /* isOffTheRecord= */ true));
    }

    @Test
    public void bringTabToFront_nullProfileCurrentIncognitoModel_nonPrimaryOtr_rejectsPrimaryOtr() {
        Profile nonPrimaryOtr =
                mProfile.getOrCreateOffTheRecordProfile(
                        new OtrProfileId("TestProfile::NonPrimaryOtr"));
        when(mTabModelSelector.getProfile(/* offTheRecord= */ false)).thenReturn(mProfile);
        when(mTabModelSelector.getProfile(/* offTheRecord= */ true)).thenReturn(nonPrimaryOtr);
        assertBringTabToFrontRejected(
                createMockTabModel(/* profile= */ null, /* isOffTheRecord= */ true),
                createMockTabModel(mIncognitoProfile, /* isOffTheRecord= */ true));
    }

    @Test
    public void bringTabToFront_nullProfileCurrentIncognitoModel_shuttingDownRegular_rejected() {
        Profile shuttingDownRegular = mock(Profile.class);
        when(shuttingDownRegular.shutdownStarted()).thenReturn(true);
        when(mTabModelSelector.getProfile(/* offTheRecord= */ false))
                .thenReturn(shuttingDownRegular);

        assertBringTabToFrontRejected(
                createMockTabModel(/* profile= */ null, /* isOffTheRecord= */ true),
                createMockTabModel(mIncognitoProfile, /* isOffTheRecord= */ true));
        verify(mTabModelSelector, never()).getProfile(/* offTheRecord= */ true);
    }
}
