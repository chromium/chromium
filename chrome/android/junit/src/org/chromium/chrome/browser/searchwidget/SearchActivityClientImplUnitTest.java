// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.searchwidget;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doAnswer;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import android.text.TextUtils;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxLoadUrlParams;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.renderer_host.ChromeNavigationUiData;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.IntentOrigin;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.SearchType;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.common.ResourceRequestBody;
import org.chromium.ui.base.PageTransition;
import org.chromium.url.GURL;

import java.util.Map;

@RunWith(BaseRobolectricTestRunner.class)
public class SearchActivityClientImplUnitTest {
    // Placeholder Activity class that guarantees the PackageName is valid for IntentUtils.
    private static class TestActivity extends Activity {}

    private static final GURL GOOD_URL = new GURL("https://abc.xyz");
    private static final GURL EMPTY_URL = GURL.emptyGURL();
    private static final ComponentName COMPONENT_TRUSTED =
            new ComponentName(ContextUtils.getApplicationContext(), SearchActivity.class);

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private @Mock ResourceRequestBody.Natives mResourceRequestBodyJni;
    private @Mock Profile mProfile;

    private final Activity mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
    private final SearchActivityClientImpl mClient =
            new SearchActivityClientImpl(mActivity, IntentOrigin.HUB);

    private OmniboxLoadUrlParams.Builder getLoadUrlParamsBuilder() {
        return new OmniboxLoadUrlParams.Builder("https://abc.xyz", PageTransition.TYPED);
    }

    @Test
    public void intentBuilder_forTextSearch() {
        @IntentOrigin
        int[] origins =
                new int[] {
                    IntentOrigin.SEARCH_WIDGET,
                    IntentOrigin.QUICK_ACTION_SEARCH_WIDGET,
                    IntentOrigin.HUB,
                };

        for (int origin : origins) {
            String action =
                    String.format(
                            SearchActivityClientImpl.ACTION_SEARCH_FORMAT,
                            origin,
                            SearchType.TEXT,
                            AutocompleteRequestType.SEARCH,
                            /* noHistory= */ 1);

            // null URL
            var client = new SearchActivityClientImpl(mActivity, origin);
            var builder = client.newIntentBuilder();
            var intent = builder.build();
            assertEquals(action, intent.getAction());
            assertNull(intent.getStringExtra(SearchActivityExtras.EXTRA_CURRENT_URL));
            assertEquals(SearchType.TEXT, SearchActivityUtils.getIntentSearchType(intent));
            assertEquals(origin, SearchActivityUtils.getIntentOrigin(intent));

            // non-null URL
            intent = builder.setPageUrl(new GURL("http://abc.xyz")).build();
            assertEquals(action, intent.getAction());
            assertEquals(
                    "http://abc.xyz/",
                    intent.getStringExtra(SearchActivityExtras.EXTRA_CURRENT_URL));
            assertEquals(SearchType.TEXT, SearchActivityUtils.getIntentSearchType(intent));
            assertEquals(origin, SearchActivityUtils.getIntentOrigin(intent));
        }
    }

    @Test
    public void intentBuilder_forVoiceSearch() {
        @IntentOrigin
        int[] origins =
                new int[] {
                    IntentOrigin.SEARCH_WIDGET,
                    IntentOrigin.QUICK_ACTION_SEARCH_WIDGET,
                    IntentOrigin.HUB,
                };

        for (int origin : origins) {
            String action =
                    String.format(
                            SearchActivityClientImpl.ACTION_SEARCH_FORMAT,
                            origin,
                            SearchType.VOICE,
                            AutocompleteRequestType.SEARCH,
                            /* noHistory= */ 1);

            // null URL
            var client = new SearchActivityClientImpl(mActivity, origin);
            var builder = client.newIntentBuilder().setSearchType(SearchType.VOICE);
            var intent = builder.build();
            assertEquals(action, intent.getAction());
            assertNull(intent.getStringExtra(SearchActivityExtras.EXTRA_CURRENT_URL));
            assertEquals(SearchType.VOICE, SearchActivityUtils.getIntentSearchType(intent));
            assertEquals(origin, SearchActivityUtils.getIntentOrigin(intent));

            // non-null URL
            intent = builder.setPageUrl(new GURL("http://abc.xyz")).build();
            assertEquals(action, intent.getAction());
            assertEquals(
                    "http://abc.xyz/",
                    intent.getStringExtra(SearchActivityExtras.EXTRA_CURRENT_URL));
            assertEquals(SearchType.VOICE, SearchActivityUtils.getIntentSearchType(intent));
            assertEquals(origin, SearchActivityUtils.getIntentOrigin(intent));
        }
    }

    @Test
    public void intentBuilder_forLensSearch() {
        @IntentOrigin
        int[] origins =
                new int[] {
                    IntentOrigin.SEARCH_WIDGET,
                    IntentOrigin.QUICK_ACTION_SEARCH_WIDGET,
                    IntentOrigin.HUB,
                };

        for (int origin : origins) {
            String action =
                    String.format(
                            SearchActivityClientImpl.ACTION_SEARCH_FORMAT,
                            origin,
                            SearchType.LENS,
                            AutocompleteRequestType.SEARCH,
                            /* noHistory= */ 1);

            // null URL
            var client = new SearchActivityClientImpl(mActivity, origin);
            var builder = client.newIntentBuilder().setSearchType(SearchType.LENS);
            var intent = builder.build();
            assertEquals(action, intent.getAction());
            assertNull(intent.getStringExtra(SearchActivityExtras.EXTRA_CURRENT_URL));
            assertEquals(SearchType.LENS, SearchActivityUtils.getIntentSearchType(intent));
            assertEquals(origin, SearchActivityUtils.getIntentOrigin(intent));

            // non-null URL
            intent = builder.setPageUrl(new GURL("http://abc.xyz")).build();
            assertEquals(action, intent.getAction());
            assertEquals(
                    "http://abc.xyz/",
                    intent.getStringExtra(SearchActivityExtras.EXTRA_CURRENT_URL));
            assertEquals(SearchType.LENS, SearchActivityUtils.getIntentSearchType(intent));
            assertEquals(origin, SearchActivityUtils.getIntentOrigin(intent));
        }
    }

    @Test
    public void intentBuilder_forAiModeRequest() {
        var intent =
                mClient.newIntentBuilder().setRequestType(AutocompleteRequestType.AI_MODE).build();

        assertEquals(
                AutocompleteRequestType.AI_MODE,
                IntentUtils.safeGetIntExtra(
                        intent,
                        SearchActivityExtras.EXTRA_REQUEST_TYPE,
                        AutocompleteRequestType.SEARCH));
        // PendingIntent equality ignores extras, so the action must carry the request type.
        assertEquals(
                String.format(
                        SearchActivityClientImpl.ACTION_SEARCH_FORMAT,
                        IntentOrigin.HUB,
                        SearchType.TEXT,
                        AutocompleteRequestType.AI_MODE,
                        /* noHistory= */ 1),
                intent.getAction());
    }

    private static boolean hasNoHistoryFlag(Intent intent) {
        return (intent.getFlags() & Intent.FLAG_ACTIVITY_NO_HISTORY) != 0;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void intentBuilder_noHistoryByDefault() {
        var intent = mClient.newIntentBuilder().build();
        assertTrue(hasNoHistoryFlag(intent));
        intent = mClient.newIntentBuilder().setMayLaunchChildActivities(false).build();
        assertTrue(hasNoHistoryFlag(intent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void intentBuilder_mayLaunchChildActivities_omitsNoHistory() {
        var intent = mClient.newIntentBuilder().setMayLaunchChildActivities(true).build();
        assertFalse(hasNoHistoryFlag(intent));
        assertEquals(
                String.format(
                        SearchActivityClientImpl.ACTION_SEARCH_FORMAT,
                        IntentOrigin.HUB,
                        SearchType.TEXT,
                        AutocompleteRequestType.SEARCH,
                        /* noHistory= */ 0),
                intent.getAction());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ONE_STEP_AIM_ACCESS)
    public void intentBuilder_mayLaunchChildActivities_flagDisabled_keepsNoHistory() {
        var intent = mClient.newIntentBuilder().setMayLaunchChildActivities(true).build();
        assertTrue(hasNoHistoryFlag(intent));
    }

    @Test
    public void buildTrustedIntent_addressesSearchActivity() {
        var intent = mClient.newIntentBuilder().build();
        assertEquals(
                intent.getComponent().getClassName().toString(), SearchActivity.class.getName());
    }

    @Test
    public void buildTrustedIntent_intentIsTrusted() {
        var intent = mClient.newIntentBuilder().build();
        assertTrue(IntentUtils.isTrustedIntentFromSelf(intent));
    }

    @Test
    public void requestOmniboxForResult_propagatesCurrentUrl() {
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(GOOD_URL).build());

        var intentForResult = Shadows.shadowOf(mActivity).getNextStartedActivityForResult();

        assertEquals(
                IntentUtils.safeGetStringExtra(
                        intentForResult.intent, SearchActivityExtras.EXTRA_CURRENT_URL),
                GOOD_URL.getSpec());
        assertEquals(mClient.getClientUniqueRequestCode(), intentForResult.requestCode);
    }

    @Test
    public void requestOmniboxForResult_acceptsEmptyUrl() {
        // This is technically an invalid case. The test verifies we still do the right thing.
        mClient.requestOmniboxForResult(mClient.newIntentBuilder().setPageUrl(EMPTY_URL).build());

        var intentForResult = Shadows.shadowOf(mActivity).getNextStartedActivityForResult();

        assertTrue(
                IntentUtils.safeHasExtra(
                        intentForResult.intent, SearchActivityExtras.EXTRA_CURRENT_URL));
        assertTrue(
                TextUtils.isEmpty(
                        IntentUtils.safeGetStringExtra(
                                intentForResult.intent, SearchActivityExtras.EXTRA_CURRENT_URL)));
        assertEquals(mClient.getClientUniqueRequestCode(), intentForResult.requestCode);
    }

    @Test
    public void requestOmniboxForResult_propagatesIncognitoStatus() {
        mClient.requestOmniboxForResult(
                mClient.newIntentBuilder().setPageUrl(GOOD_URL).setIncognito(true).build());

        var intentForResult = Shadows.shadowOf(mActivity).getNextStartedActivityForResult();

        assertTrue(
                IntentUtils.safeHasExtra(
                        intentForResult.intent, SearchActivityExtras.EXTRA_IS_INCOGNITO));
        assertEquals(
                true,
                IntentUtils.safeGetBooleanExtra(
                        intentForResult.intent, SearchActivityExtras.EXTRA_IS_INCOGNITO, false));
        assertEquals(mClient.getClientUniqueRequestCode(), intentForResult.requestCode);
    }

    @Test
    public void isOmniboxResult_validResponse() {
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);
        var intent = Shadows.shadowOf(mActivity).getResultIntent();

        // Our own responses should always be valid.
        assertTrue(mClient.isOmniboxResult(mClient.getClientUniqueRequestCode(), intent));
    }

    @Test
    public void isOmniboxResult_invalidRequestCode() {
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);
        var intent = Shadows.shadowOf(mActivity).getResultIntent();

        assertFalse(mClient.isOmniboxResult(mClient.getClientUniqueRequestCode() - 1, intent));
        assertFalse(mClient.isOmniboxResult(0, intent));
        assertFalse(mClient.isOmniboxResult(~0, intent));
    }

    @Test
    public void isOmniboxResult_untrustedReply() {
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        intent.removeExtra(IntentUtils.TRUSTED_APPLICATION_CODE_EXTRA);

        assertFalse(mClient.isOmniboxResult(mClient.getClientUniqueRequestCode(), intent));
    }

    @Test
    public void isOmniboxResult_missingDestinationUrl() {
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        intent.setData(null);

        assertFalse(mClient.isOmniboxResult(mClient.getClientUniqueRequestCode(), intent));
    }

    @Test
    public void getOmniboxResult_withInvalidUrl() {
        var intent = new Intent();
        intent.setComponent(COMPONENT_TRUSTED);
        intent.setData(Uri.parse("a b"));
        IntentUtils.addTrustedIntentExtras(intent);

        assertNull(
                mClient.getOmniboxResult(
                        mClient.getClientUniqueRequestCode(), Activity.RESULT_OK, intent));
    }

    @Test
    public void getOmniboxResult_successfulResolution_simple() {
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        LoadUrlParams result =
                mClient.getOmniboxResult(
                        mClient.getClientUniqueRequestCode(), Activity.RESULT_OK, intent);

        assertEquals("https://abc.xyz/", result.getUrl());
        assertNull(result.getVerbatimHeaders());
        assertNull(result.getPostData());
    }

    @Test
    public void getOmniboxResult_successfulResolution_withPostDataOnly() {
        var intent = new Intent();
        intent.setComponent(COMPONENT_TRUSTED);
        intent.setData(Uri.parse("https://abc.xyz"));
        intent.putExtra(IntentHandler.EXTRA_POST_DATA, new byte[] {1, 2});
        IntentUtils.addTrustedIntentExtras(intent);

        LoadUrlParams result =
                mClient.getOmniboxResult(
                        mClient.getClientUniqueRequestCode(), Activity.RESULT_OK, intent);

        assertEquals("https://abc.xyz/", result.getUrl());
        assertNull(result.getVerbatimHeaders());
        assertNull(result.getPostData());
    }

    @Test
    public void getOmniboxResult_successfulResolution_withPostDataTypeOnly() {
        var intent = new Intent();
        intent.setComponent(COMPONENT_TRUSTED);
        intent.setData(Uri.parse("https://abc.xyz"));
        intent.putExtra(IntentHandler.EXTRA_POST_DATA_TYPE, "data");
        IntentUtils.addTrustedIntentExtras(intent);

        LoadUrlParams result =
                mClient.getOmniboxResult(
                        mClient.getClientUniqueRequestCode(), Activity.RESULT_OK, intent);

        assertEquals("https://abc.xyz/", result.getUrl());
        assertNull(result.getVerbatimHeaders());
        assertNull(result.getPostData());
    }

    @Test
    public void getOmniboxResult_successfulResolution_withEmptyPostData() {
        var intent = new Intent();
        intent.setComponent(COMPONENT_TRUSTED);
        intent.setData(Uri.parse("https://abc.xyz"));
        intent.putExtra(IntentHandler.EXTRA_POST_DATA_TYPE, "data");
        intent.putExtra(IntentHandler.EXTRA_POST_DATA, new byte[] {});
        IntentUtils.addTrustedIntentExtras(intent);

        LoadUrlParams result =
                mClient.getOmniboxResult(
                        mClient.getClientUniqueRequestCode(), Activity.RESULT_OK, intent);

        assertEquals("https://abc.xyz/", result.getUrl());
        assertNull(result.getVerbatimHeaders());
        assertNull(result.getPostData());
    }

    @Test
    public void getOmniboxResult_successfulResolution_withCompletePostData() {
        ResourceRequestBody.setNativesForTesting(mResourceRequestBodyJni);
        doAnswer(i -> i.getArgument(0))
                .when(mResourceRequestBodyJni)
                .createResourceRequestBodyFromBytes(any());

        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params =
                getLoadUrlParamsBuilder()
                        .setPostData(new byte[] {1, 2})
                        .setExtraHeaders(Map.of("Content-Type", "data"))
                        .build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        // We should see the same URL on the receiving side.
        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        LoadUrlParams result =
                mClient.getOmniboxResult(
                        mClient.getClientUniqueRequestCode(), Activity.RESULT_OK, intent);

        assertEquals("https://abc.xyz/", result.getUrl());
        assertEquals("Content-Type: data", result.getVerbatimHeaders());
        assertArrayEquals(new byte[] {1, 2}, result.getPostData().getEncodedNativeForm());
        assertNull(result.getNavigationUIDataSupplier());
    }

    @Test
    public void getOmniboxResult_successfulResolution_withNavigationInitiator() {
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params =
                getLoadUrlParamsBuilder()
                        .setNavigationInitiator(
                                ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE)
                        .build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        LoadUrlParams result =
                mClient.getOmniboxResult(
                        mClient.getClientUniqueRequestCode(), Activity.RESULT_OK, intent);

        assertEquals("https://abc.xyz/", result.getUrl());
        assertTrue(result.getNavigationUIDataSupplier() instanceof ChromeNavigationUiData);
        var uiData = (ChromeNavigationUiData) result.getNavigationUIDataSupplier();
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE),
                uiData.getNavigationInitiatorForTesting());
    }

    @Test
    public void getOmniboxResult_returnsNullForNonOmniboxResult() {
        // Resolve intent with GOOD_URL. Note, we don't want to get caught in early returns - make
        // sure our intent is valid.
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        // We should see no GURL object on the receiving side: this is not our intent.
        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        assertNull(mClient.getOmniboxResult(/* requestCode= */ ~0, Activity.RESULT_OK, intent));
    }

    @Test
    public void getOmniboxResult_returnsNullForCanceledNavigation() {
        // Resolve intent with GOOD_URL. Note, we don't want to get caught in early returns - make
        // sure our intent is valid.
        var activity = Shadows.shadowOf(mActivity);
        activity.setCallingActivity(
                new ComponentName(ContextUtils.getApplicationContext(), TestActivity.class));
        var params = getLoadUrlParamsBuilder().build();
        SearchActivityUtils.resolveOmniboxRequestForResult(mActivity, params);

        // We should see an empty GURL on the receiving side.
        var intent = Shadows.shadowOf(mActivity).getResultIntent();
        assertNull(
                mClient.getOmniboxResult(
                        mClient.getClientUniqueRequestCode(), Activity.RESULT_CANCELED, intent));
    }

    @Test
    public void intentBuilder_withProfile() {
        doAnswer(i -> "Default").when(mProfile).getBaseName();

        var builder = mClient.newIntentBuilder();
        assertFalse(ProfileTokenUtils.hasProfileToken(builder.build()));

        builder.setProfile(mProfile);
        assertTrue(ProfileTokenUtils.hasProfileToken(builder.build()));
        assertTrue(ProfileTokenUtils.hasProfileToken(builder.build()));

        assertFalse(ProfileTokenUtils.hasProfileToken(builder.setProfile(null).build()));
    }

    @Test
    public void newIntentBuilder_usesSuppliedWindowId() {
        int[] windowId = {TabWindowManager.INVALID_WINDOW_ID};
        var client = new SearchActivityClientImpl(mActivity, IntentOrigin.HUB, () -> windowId[0]);
        assertFalse(
                client.newIntentBuilder()
                        .build()
                        .hasExtra(SearchActivityExtras.EXTRA_ORIGINATING_WINDOW_ID));

        // The supplier is read for every builder, not cached when the client is created.
        windowId[0] = 3;
        assertEquals(3, getWindowIdExtra(client.newIntentBuilder().build()));
    }

    private static int getWindowIdExtra(Intent intent) {
        return intent.getIntExtra(
                SearchActivityExtras.EXTRA_ORIGINATING_WINDOW_ID,
                TabWindowManager.INVALID_WINDOW_ID);
    }
}
