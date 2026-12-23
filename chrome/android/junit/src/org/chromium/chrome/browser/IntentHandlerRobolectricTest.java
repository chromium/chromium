// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.app.Activity;
import android.app.ActivityOptions;
import android.app.KeyguardManager;
import android.content.ComponentName;
import android.content.ContentProvider;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.BadParcelableException;
import android.os.Bundle;
import android.os.PowerManager;
import android.provider.Browser;
import android.util.Base64;
import android.view.Display;

import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.shadows.ShadowContentResolver;
import org.robolectric.shadows.ShadowDisplayManager;
import org.robolectric.shadows.ShadowKeyguardManager;
import org.robolectric.shadows.ShadowPowerManager;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.IntentHandler.ExternalAppId;
import org.chromium.chrome.browser.actor.ActorKeyedService;
import org.chromium.chrome.browser.actor.ActorKeyedServiceFactory;
import org.chromium.chrome.browser.actor.ActorTask;
import org.chromium.chrome.browser.actor.notifications.ActorNotificationFactory;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.CustomTabsIntentTestUtils;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicIntentConstants;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileTokenUtils;
import org.chromium.chrome.browser.renderer_host.ChromeNavigationUiData;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactoryJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.AsyncTabCreationParams;
import org.chromium.chrome.browser.tabmodel.MultiTabMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.webapps.WebappLauncherActivity;
import org.chromium.chrome.test.util.browser.webapps.WebappTestHelper;
import org.chromium.components.external_intents.ExternalNavigationHandler;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content.browser.BrowserStartupControllerImpl;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.common.Referrer;
import org.chromium.url.GURL;

import java.util.AbstractMap.SimpleImmutableEntry;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/**
 * Robolectric tests for IntentHandler. These tests do not require use of the native library (other
 * than GURL/Origin).
 */
@RunWith(BaseRobolectricTestRunner.class)
public class IntentHandlerRobolectricTest {
    private static final String[] ACCEPTED_NON_HTTP_AND_HTTPS_URLS = {
        "chrome://newtab",
        "file://foo.txt",
        "ftp://www.foo.com",
        "",
        "://javascript:80/hello",
        "ftp@https://confusing:@something.example:5/goat?sayit",
        "://www.google.com/",
        "chrome-search://food",
        "java-scr\nipt://alert", // - is significant
        "java.scr\nipt://alert", // . is significant
        "java+scr\nipt://alert", // + is significant
        "http ://time",
        "iris.beep:app"
    };

    private static final String[] REJECTED_INTENT_URLS = {
        "javascript://",
        " javascript:alert(1) ",
        "jar:http://www.example.com/jarfile.jar!/",
        "jar:http://www.example.com/jarfile.jar!/mypackage/myclass.class",
        "  \tjava\nscript\n:alert(1)  ",
        "javascript://window.opener",
        "   javascript:fun@somethings.com/yeah",
        " j\na\nr\t:f:oobarz ",
        "jar://http://@foo.com/test.html",
        "  jar://https://@foo.com/test.html",
        "javascript:http//bar.net:javascript/yes.no",
        " javascript:://window.open(1)",
        " java script:alert(1)",
        "~~~javascript://alert"
    };

    private static final String[] VALID_HTTP_AND_HTTPS_URLS = {
        "http://www.google.com",
        "http://movies.nytimes.com/movie/review?"
                + "res=9405EFDB1E3BE23BBC4153DFB7678382659EDE&partner=Rotten Tomatoes",
        "https://www.gmail.com",
        "http://www.example.com/\u00FCmlat.html&q=name",
        "http://www.example.com/quotation_\"",
        "http://www.example.com/lessthansymbol_<",
        "http://www.example.com/greaterthansymbol_>",
        "http://www.example.com/poundcharacter_#",
        "http://www.example.com/percentcharacter_%",
        "http://www.example.com/leftcurlybrace_{",
        "http://www.example.com/rightcurlybrace_}",
        "http://www.example.com/verticalpipe_|",
        "http://www.example.com/backslash_\\",
        "http://www.example.com/caret_^",
        "http://www.example.com/tilde_~",
        "http://www.example.com/leftsquarebracket_[",
        "http://www.example.com/rightsquarebracket_]",
        "http://www.example.com/graveaccent_`",
        "www.example.com",
        "www.google.com",
        "www.bing.com",
        "notreallyaurl",
        "https:awesome@google.com/haha.gif",
        "//www.google.com"
    };

    private static final String[] REJECTED_GOOGLECHROME_URLS = {
        IntentHandler.GOOGLECHROME_SCHEME + "://reddit.com",
        IntentHandler.GOOGLECHROME_SCHEME + "://navigate?reddit.com",
        IntentHandler.GOOGLECHROME_SCHEME + "://navigate?urlreddit.com",
        IntentHandler.GOOGLECHROME_SCHEME
                + "://navigate?url=content://com.android.chrome.FileProvider",
    };

    private static final String[][] INTENT_URLS_AND_TYPES_FOR_MHTML = {
        {"file://foo.mhtml", ""},
        {"file://foo.mht", ""},
        {"file://foo!.mht", ""},
        {"file://foo!.mhtml", ""},
        {"file://foo.mhtml", "application/octet-stream"},
        {"file://foo.mht", "application/octet-stream"},
        {"file://foo", "multipart/related"},
        {"file://foo", "message/rfc822"},
        {"file://foo", "Multipart/Related"},
        {"file://foo", "Message/RFC822"},
        {"content://example.com/1", "multipart/related"},
        {"content://example.com/1", "message/rfc822"},
        {"content://example.com/1", "Multipart/Related"},
        {"content://example.com/1", "Message/RFC822"},
    };

    private static final String[][] INTENT_URLS_AND_TYPES_NOT_FOR_MHTML = {
        {"http://www.example.com", ""},
        {"ftp://www.example.com", ""},
        {"file://foo", ""},
        {"file://foo", "application/octet-stream"},
        {"file://foo.txt", ""},
        {"file://foo.mhtml", "text/html"},
        {"content://example.com/1", ""},
        {"content://example.com/1", "text/html"},
    };

    private static final Object[][] SHARE_INTENT_CASES = {
        {"Check this out! https://example.com/foo#bar", "https://example.com/foo#bar", 1},
        {
            "This http://www.example.com URL is bussin fr fr.\nhttp://www.example.com/foo",
            "http://www.example.com/foo",
            2
        },
        {"http://one.com https://two.com http://three.com http://four.com", "https://two.com", 4},
        {"https://example.com", "https://example.com", 1},
        {"https://example.com Sent from my iPhone.", "https://example.com", 1},
        {"https://example.com\nSent from my iPhone.", "https://example.com", 1},
        {"~(_8^(|)", null, 0},
        {"", null, 0},
        {null, null, 0},
    };

    private static final String GOOGLE_URL = "https://www.google.com";

    private Intent mIntent;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock IntentHandler.Natives mNativeMock;
    @Mock ExternalIntentUrlChecker.Natives mExternalIntentUrlCheckerNativeMock;
    @Mock private ContentProvider mContentProvider;

    private ShadowPowerManager mShadowPowerManager;
    private ShadowKeyguardManager mShadowKeyguardManager;

    private void processUrls(String[] urls, boolean isValid) {
        List<String> failedTests = new ArrayList<>();

        for (String url : urls) {
            mIntent.setData(Uri.parse(url));
            if (IntentHandler.isSchemeValid(url) != isValid) {
                failedTests.add(url);
            }
        }
        Assert.assertTrue(failedTests.toString(), failedTests.isEmpty());
    }

    private void checkIntentForMhtmlFileOrContent(String[][] urlsAndTypes, boolean isValid) {
        List<String> failedTests = new ArrayList<>();

        for (String[] urlAndType : urlsAndTypes) {
            Uri url = Uri.parse(urlAndType[0]);
            String type = urlAndType[1];
            if (type.isEmpty()) {
                mIntent.setData(url);
            } else {
                mIntent.setDataAndType(url, type);
            }
            if (IntentHandler.isIntentForMhtmlFileOrContent(mIntent) != isValid) {
                failedTests.add(url.toString() + "," + type);
            }
        }
        Assert.assertTrue(
                "Expect " + isValid + " Actual " + !isValid + ": " + failedTests.toString(),
                failedTests.isEmpty());
    }

    @Before
    public void setUp() {
        IntentHandlerJni.setInstanceForTesting(mNativeMock);

        ExternalIntentUrlCheckerJni.setInstanceForTesting(mExternalIntentUrlCheckerNativeMock);
        lenient()
                .when(mExternalIntentUrlCheckerNativeMock.validateUrl(any()))
                .thenAnswer(
                        invocation -> {
                            GURL url = invocation.getArgument(0);
                            return url.getSpec().startsWith(GOOGLE_URL);
                        });

        IntentHandler.setTestIntentsEnabled(false);
        mIntent = new Intent();
        Context appContext = ApplicationProvider.getApplicationContext();
        mShadowPowerManager =
                Shadows.shadowOf((PowerManager) appContext.getSystemService(Context.POWER_SERVICE));
        mShadowKeyguardManager =
                Shadows.shadowOf(
                        (KeyguardManager) appContext.getSystemService(Context.KEYGUARD_SERVICE));
    }

    /**
     * Verifies that `createLoadUrlParamsForIntent` sets an opaque initiator origin for untrusted
     * intents and a null initiator origin for trusted intents from Chrome.
     */
    @Test
    public void testNewIntentInitiator() throws Exception {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        Assert.assertTrue(params.getInitiatorOrigin().isOpaque());

        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        Assert.assertNull(params.getInitiatorOrigin());
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testGoogleChromeScheme() {
        processUrls(new String[] {"googlechrome://navigate?url=https://www.google.com"}, true);
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testGoogleChromeScheme_Invalid() {
        processUrls(new String[] {"googlechrome://navigate?url=javascript:alert(1)"}, false);
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testAcceptedUrls() {
        processUrls(ACCEPTED_NON_HTTP_AND_HTTPS_URLS, true);
        processUrls(VALID_HTTP_AND_HTTPS_URLS, true);
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRejectedUrls() {
        processUrls(REJECTED_INTENT_URLS, false);
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testAcceptedGoogleChromeSchemeNavigateUrls() {
        String[] expectedAccepts = new String[VALID_HTTP_AND_HTTPS_URLS.length];
        for (int i = 0; i < VALID_HTTP_AND_HTTPS_URLS.length; ++i) {
            expectedAccepts[i] =
                    IntentHandler.GOOGLECHROME_SCHEME
                            + ExternalNavigationHandler.SELF_SCHEME_NAVIGATE_PREFIX
                            + VALID_HTTP_AND_HTTPS_URLS[i];
        }
        processUrls(expectedAccepts, true);
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRejectedGoogleChromeSchemeNavigateUrls() {
        // Test all of the rejected URLs after prepending googlechrome://navigate?url.
        String[] expectedRejections = new String[REJECTED_INTENT_URLS.length];
        for (int i = 0; i < REJECTED_INTENT_URLS.length; ++i) {
            expectedRejections[i] =
                    IntentHandler.GOOGLECHROME_SCHEME
                            + ExternalNavigationHandler.SELF_SCHEME_NAVIGATE_PREFIX
                            + REJECTED_INTENT_URLS[i];
        }
        processUrls(expectedRejections, false);
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRejectedGoogleChromeSchemeUrls() {
        List<String> failedTests = new ArrayList<>();

        for (String url : REJECTED_GOOGLECHROME_URLS) {
            mIntent.setData(Uri.parse(url));
            if (IntentHandler.getUrlFromIntent(mIntent) != null) {
                failedTests.add(url);
            }
        }
        Assert.assertTrue(failedTests.toString(), failedTests.isEmpty());
    }

    @Test
    @Feature({"Android-Appbase"})
    public void testUrlFromIntent_WebappUrl() {
        Intent webappLauncherActivityIntent =
                WebappTestHelper.createMinimalWebappIntent("id", GOOGLE_URL);
        WebappLauncherActivity.LaunchData launchData =
                new WebappLauncherActivity.LaunchData(
                        "id",
                        GOOGLE_URL,
                        /* webApkPackageName= */ null,
                        /* isSplashProvidedByWebApk= */ false);
        mIntent =
                WebappLauncherActivity.createIntentToLaunchForWebapp(
                        webappLauncherActivityIntent, launchData);
        Assert.assertEquals(GOOGLE_URL, IntentHandler.getUrlFromIntent(mIntent));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testNullUrlIntent() {
        mIntent.setData(null);
        String url = IntentHandler.getUrlFromIntent(mIntent);
        Assert.assertTrue(
                "Intent with null data should be valid", IntentHandler.isSchemeValid(url));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testReferrerUrl_customTabIntentWithSession() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent =
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        context, "https://www.google.com/");
        Assert.assertTrue(
                CustomTabsConnection.getInstance()
                        .newSession(CustomTabsSessionToken.getSessionTokenFromIntent(intent)));
        Assert.assertEquals(
                "android-app://org.chromium.chrome",
                IntentHandler.getReferrerUrlIncludingExtraHeaders(intent));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testGeneratedReferrer() {
        Context context = ApplicationProvider.getApplicationContext();
        String packageName = context.getPackageName();
        String referrer = IntentHandler.constructValidReferrerForAuthority(packageName).getUrl();
        Assert.assertEquals("android-app://" + packageName, referrer);
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testmaybeAddAdditionalContentHeaders() {
        String contentUrl = "content://com.example.org/document/1";
        Intent intent = new Intent();

        Assert.assertNull(IntentHandler.maybeAddAdditionalContentHeaders(null, null, null));
        // Null URL.
        Assert.assertNull(IntentHandler.maybeAddAdditionalContentHeaders(intent, null, null));
        // Null intent.
        Assert.assertNull(IntentHandler.maybeAddAdditionalContentHeaders(null, contentUrl, null));
        // Null type.
        Assert.assertNull(IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, null));
        // Empty type.
        intent.setType("");
        Assert.assertNull(IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, null));

        // Type not used by MHTML.
        intent.setType("text/plain");
        Assert.assertNull(IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, null));

        // MHTML type with no extra headers.
        intent.setType("multipart/related");
        Assert.assertEquals(
                "X-Chrome-intent-type: multipart/related",
                IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, null));

        // MHTML type with extra headers.
        intent.setType("multipart/related");
        Assert.assertEquals(
                "Foo: bar\nX-Chrome-intent-type: multipart/related",
                IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, "Foo: bar"));

        // Different MHTML type.
        intent.setType("message/rfc822");
        Assert.assertEquals(
                "X-Chrome-intent-type: message/rfc822",
                IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, null));

        // Different MHTML type with extra headers.
        intent.setType("message/rfc822");
        Assert.assertEquals(
                "Foo: bar\nX-Chrome-intent-type: message/rfc822",
                IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, "Foo: bar"));

        // Mixed-case MHTML types.
        intent.setType("Multipart/Related");
        Assert.assertEquals(
                "X-Chrome-intent-type: Multipart/Related",
                IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, null));

        intent.setType("Message/RFC822");
        Assert.assertEquals(
                "X-Chrome-intent-type: Message/RFC822",
                IntentHandler.maybeAddAdditionalContentHeaders(intent, contentUrl, null));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testIsIntentForMhtmlFileOrContent() {
        checkIntentForMhtmlFileOrContent(INTENT_URLS_AND_TYPES_FOR_MHTML, true);
        checkIntentForMhtmlFileOrContent(INTENT_URLS_AND_TYPES_NOT_FOR_MHTML, false);
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testIsIntentForMhtmlFileOrContent_WithPreResolvedUrl() {
        ShadowContentResolver.registerProviderInternal("com.example.mhtml", mContentProvider);

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setDataAndType(
                Uri.parse("content://com.example.mhtml/archive"), "multipart/related");

        assertTrue(
                IntentHandler.isIntentForMhtmlFileOrContent(
                        intent, "content://com.example.mhtml/archive"));
        assertFalse(IntentHandler.isIntentForMhtmlFileOrContent(intent, null));
        assertFalse(
                IntentHandler.isIntentForMhtmlFileOrContent(
                        intent,
                        "chrome-native://pdf/link?url=content://com.example.mhtml/archive"));
        verify(mContentProvider, never()).getType(any());
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testCreateTrustedOpenNewTabIntent() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent = IntentHandler.createTrustedOpenNewTabIntent(context, true);

        assertEquals(Intent.ACTION_VIEW, intent.getAction());
        assertEquals(intent.getData(), Uri.parse(getOriginalNativeNtpUrl()));
        assertTrue(intent.getBooleanExtra(Browser.EXTRA_CREATE_NEW_TAB, false));
        assertTrue(IntentHandler.wasIntentSenderChrome(intent));
        assertTrue(intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));

        intent = IntentHandler.createTrustedOpenNewTabIntent(context, false);
        assertFalse(intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testCreateTrustedOpenNewWindowIntent() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent = IntentHandler.createTrustedOpenNewWindowIntent(context, true);

        assertEquals(
                Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK,
                intent.getFlags());
        assertTrue(intent.getBooleanExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, false));
        assertTrue(IntentHandler.wasIntentSenderChrome(intent));
        assertTrue(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));

        intent = IntentHandler.createTrustedOpenNewWindowIntent(context, false);
        assertFalse(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, true));
    }

    /** Test that IntentHandler#shouldIgnoreIntent() returns false for Webapp launch intents. */
    @Test
    @Feature({"Android-AppBase"})
    public void testShouldIgnoreIntentWebapp() {
        Intent webappLauncherActivityIntent =
                WebappTestHelper.createMinimalWebappIntent("id", GOOGLE_URL);
        WebappLauncherActivity.LaunchData launchData =
                new WebappLauncherActivity.LaunchData(
                        "id",
                        GOOGLE_URL,
                        /* webApkPackageName= */ null,
                        /* isSplashProvidedByWebApk= */ false);
        Intent intent =
                WebappLauncherActivity.createIntentToLaunchForWebapp(
                        webappLauncherActivityIntent, launchData);

        assertFalse(IntentHandler.shouldIgnoreIntent(intent, null));
    }

    /**
     * Test that IntentHandler#shouldIgnoreIntent() returns true for Incognito non-Custom Tab
     * Intents.
     */
    @Test
    @Feature({"Android-AppBase"})
    public void testShouldIgnoreIncognitoIntent() {
        Intent intent = new Intent(GOOGLE_URL);
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
        assertTrue(IntentHandler.shouldIgnoreIntent(intent, null));
    }

    /**
     * Test that IntentHandler#shouldIgnoreIntent() returns false for Incognito non-Custom Tab
     * Intents if they come from Chrome.
     */
    @Test
    @Feature({"Android-AppBase"})
    public void testShouldIgnoreIncognitoIntent_trusted() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent intent = IntentHandler.createTrustedOpenNewTabIntent(context, true);
        assertFalse(IntentHandler.shouldIgnoreIntent(intent, null));
        intent = IntentHandler.createTrustedOpenNewWindowIntent(context, true);
        assertFalse(IntentHandler.shouldIgnoreIntent(intent, null));
    }

    /**
     * Test that IntentHandler#shouldIgnoreIntent() returns false for Incognito Custom Tab Intents.
     */
    @Test
    @Feature({"Android-AppBase"})
    public void testShouldIgnoreIncognitoIntent_customTab() {
        Intent intent = new Intent(GOOGLE_URL);
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
        assertFalse(IntentHandler.shouldIgnoreIntent(intent, /* isCustomTab= */ true));
    }

    @Test
    public void testIgnoreUnauthenticatedBringToFront() {
        int tabId = 1;
        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        tabId, IntentHandler.BringToFrontSource.ACTIVATE_TAB);
        assertEquals(tabId, IntentHandler.getBringTabToFrontId(intent));

        intent.removeExtra("trusted_application_code_extra");
        assertEquals(Tab.INVALID_TAB_ID, IntentHandler.getBringTabToFrontId(intent));
    }

    @Test
    public void testRewriteFromHistoryIntent() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse("about:blank"));
        intent.setComponent(
                new ComponentName(
                        ContextUtils.getApplicationContext(), IntentHandlerRobolectricTest.class));
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        intent.putExtra("key", true);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        assertEquals(intent, IntentHandler.rewriteFromHistoryIntent(intent, null));

        Intent expected = new Intent(intent);
        expected.setAction(Intent.ACTION_MAIN);
        expected.removeExtra("key");
        expected.addCategory(Intent.CATEGORY_LAUNCHER);
        expected.setData(null);

        Intent newIntent = IntentHandler.rewriteFromHistoryIntent(intent, new Bundle());
        assertEquals(expected.toUri(0), newIntent.toUri(0));

        intent.addFlags(Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY);
        expected.addFlags(Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY);
        newIntent = IntentHandler.rewriteFromHistoryIntent(intent, null);
        assertEquals(expected.toUri(0), newIntent.toUri(0));
    }

    @Test
    public void testRewriteFromHistoryIntent_KeepsProfileToken() {
        Profile profile = mock(Profile.class);
        when(profile.getBaseName()).thenReturn("Default");

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse("about:blank"));
        intent.setComponent(
                new ComponentName(
                        ContextUtils.getApplicationContext(), IntentHandlerRobolectricTest.class));
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        ProfileTokenUtils.addProfileToIntent(profile, intent);
        String profileToken = ProfileTokenUtils.getProfileToken(intent);
        assertNotNull(profileToken);

        Intent newIntent = IntentHandler.rewriteFromHistoryIntent(intent, new Bundle());
        assertEquals(Intent.ACTION_MAIN, newIntent.getAction());
        assertNull(newIntent.getData());
        assertEquals(profileToken, ProfileTokenUtils.getProfileToken(newIntent));

        intent.addFlags(Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY);
        newIntent = IntentHandler.rewriteFromHistoryIntent(intent, null);
        assertEquals(Intent.ACTION_MAIN, newIntent.getAction());
        assertEquals(profileToken, ProfileTokenUtils.getProfileToken(newIntent));
    }

    @Test
    public void testGetUrlFromShareIntent() {
        Intent intent = new Intent(Intent.ACTION_SEND);
        intent.setType("text/plain");
        Assert.assertNull(IntentHandler.getUrlFromShareIntent(intent));
        for (Object[] shareCase : SHARE_INTENT_CASES) {
            intent.putExtra(Intent.EXTRA_TEXT, (String) shareCase[0]);
            Assert.assertEquals((String) shareCase[1], IntentHandler.getUrlFromShareIntent(intent));
        }
    }

    @Test
    public void testGetAllUrlsFromShareIntent() {
        Profile profile = mock(Profile.class);
        Intent intent = new Intent(Intent.ACTION_SEND);
        intent.setType("text/plain");
        Assert.assertTrue(IntentHandler.getAllUrlsFromShareIntent(intent, profile).isEmpty());
        for (Object[] shareCase : SHARE_INTENT_CASES) {
            intent.putExtra(Intent.EXTRA_TEXT, (String) shareCase[0]);
            List<String> urls = IntentHandler.getAllUrlsFromShareIntent(intent, profile);
            Assert.assertEquals((int) shareCase[2], urls.size());
            if ((int) shareCase[2] > 0) {
                Assert.assertEquals((String) shareCase[1], urls.get(urls.size() - 1));
            }
        }
    }

    @Test
    public void testGetAllUrlsFromShareIntent_usesSuppliedProfileAndFailsClosed() {
        BrowserStartupControllerImpl startupController = mock(BrowserStartupControllerImpl.class);
        when(startupController.isFullBrowserStarted()).thenReturn(true);
        BrowserStartupControllerImpl.overrideInstanceForTest(startupController);
        AutocompleteController.setInstanceForTesting(null);

        TemplateUrlServiceFactory.Natives templateUrlFactoryJni =
                mock(TemplateUrlServiceFactory.Natives.class);
        TemplateUrlServiceFactoryJni.setInstanceForTesting(templateUrlFactoryJni);
        TemplateUrlService templateUrlService = mock(TemplateUrlService.class);
        String searchUrl = "https://www.google.com/search?q=test+query";
        when(templateUrlService.getUrlForSearchQuery("test query")).thenReturn(searchUrl);

        Profile profile = mock(Profile.class);
        when(profile.isNativeInitialized()).thenReturn(true);
        when(profile.shutdownStarted()).thenReturn(false);
        when(templateUrlFactoryJni.getTemplateUrlService(profile)).thenReturn(templateUrlService);

        Intent intent = new Intent(Intent.ACTION_SEND);
        intent.setType("text/plain");
        intent.putExtra(Intent.EXTRA_TEXT, "test query");

        Assert.assertEquals(
                List.of(searchUrl), IntentHandler.getAllUrlsFromShareIntent(intent, profile));
        verify(templateUrlFactoryJni).getTemplateUrlService(profile);

        when(profile.shutdownStarted()).thenReturn(true);
        Assert.assertTrue(IntentHandler.getAllUrlsFromShareIntent(intent, profile).isEmpty());
        when(profile.shutdownStarted()).thenReturn(false);

        ProfileManager.setLastUsedProfileForTesting(profile);
        when(templateUrlService.getUrlForSearchQuery("test query")).thenReturn("");
        Assert.assertTrue(IntentHandler.getAllUrlsFromShareIntent(intent, profile).isEmpty());
        Assert.assertNull(IntentHandler.getUrlFromShareIntent(intent));

        Profile uninitializedProfile = mock(Profile.class);
        when(uninitializedProfile.isNativeInitialized()).thenReturn(false);
        Assert.assertTrue(
                IntentHandler.getAllUrlsFromShareIntent(intent, uninitializedProfile).isEmpty());
    }

    @Test
    public void testNewIntentInitiatorFromNewTabUrl() {
        int tabId = 1;
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        IntentHandler.setTabId(intent, tabId);

        // Setup the tab's LoadUrlParams.
        Referrer urlReferrer = new Referrer(GOOGLE_URL, 0);
        LoadUrlParams loadUrlParams = new LoadUrlParams(GOOGLE_URL);
        loadUrlParams.setReferrer(urlReferrer);
        AsyncTabParamsManagerSingleton.getInstance()
                .add(tabId, new AsyncTabCreationParams(loadUrlParams));

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        Assert.assertEquals("LoadUrlParams should match.", loadUrlParams, params);
        Assert.assertNotNull("The referrer should be non-null.", params.getReferrer());
    }

    @Test
    public void testScreenOffNoContext() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        mShadowPowerManager.turnScreenOn(false);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(intent, null));
        mShadowPowerManager.turnScreenOn(true);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(intent, null));
        mShadowPowerManager.turnScreenOn(false);
        intent = new Intent(Intent.ACTION_MAIN);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(intent, null));
        intent.setData(Uri.parse(GOOGLE_URL));
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(intent, null));
    }

    @Test
    public void testScreenOffOneDisplay() {
        ActivityController<Activity> controller =
                Robolectric.buildActivity(
                        Activity.class,
                        null,
                        ActivityOptions.makeBasic()
                                .setLaunchDisplayId(Display.DEFAULT_DISPLAY)
                                .toBundle());
        Activity activity = controller.setup().get();

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        mShadowPowerManager.turnScreenOn(false);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(intent, activity));
        mShadowPowerManager.turnScreenOn(true);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(intent, activity));
        mShadowPowerManager.turnScreenOn(false);
        intent = new Intent(Intent.ACTION_MAIN);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(intent, activity));
        intent.setData(Uri.parse(GOOGLE_URL));
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(intent, activity));
    }

    @Test
    public void testScreenOffTwoDisplays() {
        int extDisplayId = ShadowDisplayManager.addDisplay("");
        ActivityController<Activity> controller =
                Robolectric.buildActivity(
                        Activity.class,
                        null,
                        ActivityOptions.makeBasic().setLaunchDisplayId(extDisplayId).toBundle());
        Activity activity = controller.setup().get();
        ShadowPowerManager shadowPowerManagerAct =
                Shadows.shadowOf((PowerManager) activity.getSystemService(Context.POWER_SERVICE));

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        // Test with main screen on
        mShadowPowerManager.turnScreenOn(true);
        shadowPowerManagerAct.turnScreenOn(false);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(intent, activity));
        shadowPowerManagerAct.turnScreenOn(true);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(intent, activity));
        // Test with main screen off
        mShadowPowerManager.turnScreenOn(false);
        shadowPowerManagerAct.turnScreenOn(false);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(intent, activity));
        shadowPowerManagerAct.turnScreenOn(true);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(intent, activity));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BLOCK_INTENTS_WHILE_LOCKED)
    public void testPhoneLocked() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        mShadowKeyguardManager.setKeyguardLocked(true);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(intent, null));
        mShadowKeyguardManager.setKeyguardLocked(false);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(intent, null));
        mShadowKeyguardManager.setKeyguardLocked(true);
        intent = new Intent(Intent.ACTION_MAIN);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(intent, null));
        intent.setData(Uri.parse(GOOGLE_URL));
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(intent, null));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testChromeInternalUrlsAllowedFromSelf() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent trustedIntent = new Intent(Intent.ACTION_VIEW);
        trustedIntent.setData(Uri.parse("http://www.google.com"));
        trustedIntent.setPackage(context.getPackageName());
        IntentUtils.addTrustedIntentExtras(trustedIntent);

        Assert.assertTrue(IntentHandler.wasIntentSenderChrome(trustedIntent));

        trustedIntent.setData(Uri.parse("chrome://credits"));
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(trustedIntent, null));

        trustedIntent.setData(Uri.parse("chrome-native://newtab"));
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(trustedIntent, null));

        trustedIntent.setData(
                Uri.parse("chrome-native://pdf/link?url=content%3A%2F%2Ftest.provider%2Ftest.pdf"));
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(trustedIntent, null));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testChromeInternalUrlsBlockedForUntrustedSources() {
        Intent untrustedIntent = new Intent(Intent.ACTION_VIEW);
        Assert.assertFalse(IntentHandler.wasIntentSenderChrome(untrustedIntent));

        untrustedIntent.setData(Uri.parse("chrome://credits"));
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));

        untrustedIntent.setData(Uri.parse("chrome-native://newtab"));
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));

        untrustedIntent.setData(
                Uri.parse("chrome-native://pdf/link?url=content%3A%2F%2Ftest.provider%2Ftest.pdf"));
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));

        untrustedIntent.addCategory("com.fake.category");
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testContentPdfUrlAllowedForExternalSources() {
        Mockito.doReturn(true).when(mExternalIntentUrlCheckerNativeMock).validateUrl(any());
        Intent externalIntent = new Intent(Intent.ACTION_VIEW);
        externalIntent.setData(Uri.parse("content://test.provider/document.pdf"));
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(externalIntent, null));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testChromeFileProviderBlockedForUntrustedIntent() {
        Intent untrustedIntent = new Intent(Intent.ACTION_VIEW);
        String packageName = ContextUtils.getApplicationContext().getPackageName();
        untrustedIntent.setData(
                Uri.parse("content://" + packageName + ".FileProvider/document.pdf"));
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));

        String encodedPackageName = packageName.replace(".", "%2E");
        untrustedIntent.setData(
                Uri.parse("content://" + encodedPackageName + ".FileProvider/downloads/doc.pdf"));
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testChromeInternalUrlsAllowedForWhitelistedUrls() {
        Intent untrustedIntent = new Intent(Intent.ACTION_VIEW);
        Assert.assertFalse(IntentHandler.wasIntentSenderChrome(untrustedIntent));

        untrustedIntent.setData(Uri.parse("about:blank"));
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));

        untrustedIntent.setData(Uri.parse("about://blank"));
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRefererUrl_signedExtraReferrer() {
        Context context = ApplicationProvider.getApplicationContext();
        Intent trustedIntent = new Intent(Intent.ACTION_VIEW);
        trustedIntent.setData(Uri.parse(GOOGLE_URL));
        trustedIntent.putExtra(Intent.EXTRA_REFERRER, Uri.parse(GOOGLE_URL));
        trustedIntent.setPackage(context.getPackageName());
        IntentUtils.addTrustedIntentExtras(trustedIntent);

        Assert.assertTrue(IntentHandler.wasIntentSenderChrome(trustedIntent));

        Assert.assertEquals(
                GOOGLE_URL, IntentHandler.getReferrerUrlIncludingExtraHeaders(trustedIntent));
        Assert.assertNull(IntentHandler.getExtraHeadersFromIntent(trustedIntent));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testDetermineExternalIntentSource() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.putExtra(
                IntentHandler.EXTRA_ACTIVITY_REFERRER,
                "android-app://com.google.android.apps.nexuslauncher");
        assertEquals(
                ExternalAppId.PIXEL_LAUNCHER,
                IntentHandler.determineExternalIntentSource(intent, activity));

        intent.putExtra(
                IntentHandler.EXTRA_ACTIVITY_REFERRER,
                "android-app://com.sec.android.app.launcher");
        assertEquals(
                ExternalAppId.SAMSUNG_LAUNCHER,
                IntentHandler.determineExternalIntentSource(intent, activity));
    }

    @Test
    @Feature({"Android-AppBase"})
    @EnableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void testDetermineExternalIntentSource_ContentUriDoesNotQueryContentResolver() {
        ShadowContentResolver.registerProviderInternal("com.example.pdf", mContentProvider);

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse("content://com.example.pdf/document.pdf"));

        assertEquals(
                ExternalAppId.OTHER, IntentHandler.determineExternalIntentSource(intent, null));
        verify(mContentProvider, never()).getType(any());
    }

    @Test
    @Feature({"Android-AppBase"})
    @DisableFeatures(ChromeFeatureList.CLANK_STARTUP_TAB_OPTIMIZATIONS)
    public void
            testDetermineExternalIntentSource_ContentUriQueriesContentResolverWhenFlagDisabled() {
        ShadowContentResolver.registerProviderInternal("com.example.pdf", mContentProvider);

        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse("content://com.example.pdf/document.pdf"));

        assertEquals(
                ExternalAppId.OTHER, IntentHandler.determineExternalIntentSource(intent, null));
        verify(mContentProvider).getType(any());
    }

    @Test
    public void testScrollToTextFragment_Trusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        intent.putExtra(IntentHandler.EXTRA_SCROLL_TO_TEXT_FRAGMENT, "selector");
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        assertEquals("selector", params.getInternalScrollToTextFragment());
    }

    @Test
    public void testScrollToTextFragment_Untrusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        intent.putExtra(IntentHandler.EXTRA_SCROLL_TO_TEXT_FRAGMENT, "selector");

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        Assert.assertNull(params.getInternalScrollToTextFragment());
    }

    @Test
    public void testNavigationInitiator_Trusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        intent.putExtra(
                IntentHandler.EXTRA_NAVIGATION_INITIATOR,
                ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE);
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        assertTrue(params.getNavigationUIDataSupplier() instanceof ChromeNavigationUiData);
        var uiData = (ChromeNavigationUiData) params.getNavigationUIDataSupplier();
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE),
                uiData.getNavigationInitiatorForTesting());
    }

    @Test
    public void testNavigationInitiator_TrustedAimMode() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        intent.putExtra(
                IntentHandler.EXTRA_NAVIGATION_INITIATOR,
                ChromeNavigationInitiator.OMNIBOX_AI_MODE);
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        assertTrue(params.getNavigationUIDataSupplier() instanceof ChromeNavigationUiData);
        var uiData = (ChromeNavigationUiData) params.getNavigationUIDataSupplier();
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_AI_MODE),
                uiData.getNavigationInitiatorForTesting());
    }

    @Test
    public void testNavigationInitiator_UntrustedIgnored() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        intent.putExtra(
                IntentHandler.EXTRA_NAVIGATION_INITIATOR,
                ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE);

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        assertNull(params.getNavigationUIDataSupplier());
    }

    @Test
    public void testNavigationInitiator_UnknownValueIgnored() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(GOOGLE_URL));
        intent.putExtra(IntentHandler.EXTRA_NAVIGATION_INITIATOR, 999);
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, intent, 0);
        assertNull(params.getNavigationUIDataSupplier());
    }

    @Test
    public void testCreateLoadUrlParamsForIntent_HandoffRecordsReceivedWithTextFragment() {
        Intent handoffIntent = new Intent(Intent.ACTION_VIEW);
        handoffIntent.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);

        HistogramWatcher withFragmentWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.ScrollPosition.ReceivedWithTextFragment", true);
        IntentHandler.createLoadUrlParamsForIntent(
                GOOGLE_URL + "#:~:text=hello%20world", handoffIntent, 0);
        withFragmentWatcher.assertExpected();

        HistogramWatcher withoutFragmentWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Handoff.ScrollPosition.ReceivedWithTextFragment", false);
        IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, handoffIntent, 0);
        withoutFragmentWatcher.assertExpected();
    }

    @Test
    public void testShouldIgnoreIntent_TabGroupMetadata() {
        // Trusted source should be allowed.
        Intent trustedIntent =
                createTabGroupIntent(/* isIncognito= */ false, /* isTrusted= */ true);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(trustedIntent, null));

        // Untrusted source should be ignored.
        Intent untrustedIntent =
                createTabGroupIntent(/* isIncognito= */ false, /* isTrusted= */ false);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));

        // Untrusted incognito should also be ignored.
        Intent untrustedIncognito =
                createTabGroupIntent(/* isIncognito= */ true, /* isTrusted= */ false);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIncognito, null));

        // Untrusted Custom Tab should also be ignored.
        Assert.assertTrue(
                IntentHandler.shouldIgnoreIntent(untrustedIntent, /* isCustomTab= */ true));
    }

    @Test
    public void testShouldIgnoreIntent_MultiTabMetadata() {
        // Trusted source should be allowed.
        Intent trustedIntent =
                createMultiTabIntent(/* isIncognito= */ false, /* isTrusted= */ true);
        Assert.assertFalse(IntentHandler.shouldIgnoreIntent(trustedIntent, null));

        // Untrusted source should be ignored.
        Intent untrustedIntent =
                createMultiTabIntent(/* isIncognito= */ false, /* isTrusted= */ false);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIntent, null));

        // Untrusted incognito should also be ignored.
        Intent untrustedIncognito =
                createMultiTabIntent(/* isIncognito= */ true, /* isTrusted= */ false);
        Assert.assertTrue(IntentHandler.shouldIgnoreIntent(untrustedIncognito, null));

        // Untrusted Custom Tab should also be ignored.
        Assert.assertTrue(
                IntentHandler.shouldIgnoreIntent(untrustedIntent, /* isCustomTab= */ true));
    }

    @Test
    public void testGetUrlFromIntent_Handoff() {
        String handoffUrl = "https://www.google.com/search#:~:text=hello%20world";

        // Component-targeted Handoff intent (null action, null data, no BROWSABLE).
        Intent validHandoff = new Intent();
        validHandoff.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        validHandoff.putExtra(IntentHandler.EXTRA_HANDOFF_URL, handoffUrl);
        assertTrue(IntentHandler.isIntentFromHandoff(validHandoff));
        assertEquals(handoffUrl, IntentHandler.getUrlFromIntent(validHandoff));

        // Missing EXTRA_INVOKED_FROM_HANDOFF must ignore EXTRA_HANDOFF_URL.
        Intent missingFlag = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        missingFlag.putExtra(
                IntentHandler.EXTRA_HANDOFF_URL,
                "filesystem:http://127.0.0.1:8000/temporary/cached_entry");
        assertFalse(IntentHandler.isIntentFromHandoff(missingFlag));
        assertEquals("https://example.com", IntentHandler.getUrlFromIntent(missingFlag));

        // CATEGORY_BROWSABLE with data URI must ignore EXTRA_HANDOFF_URL.
        Intent browsableWithData = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        browsableWithData.addCategory(Intent.CATEGORY_BROWSABLE);
        browsableWithData.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        browsableWithData.putExtra(IntentHandler.EXTRA_HANDOFF_URL, handoffUrl);
        assertFalse(IntentHandler.isIntentFromHandoff(browsableWithData));
        assertEquals("https://example.com", IntentHandler.getUrlFromIntent(browsableWithData));

        // ACTION_MAIN + CATEGORY_BROWSABLE with null data URI must also be rejected.
        Intent browsableMain = new Intent(Intent.ACTION_MAIN);
        browsableMain.addCategory(Intent.CATEGORY_BROWSABLE);
        browsableMain.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        browsableMain.putExtra(IntentHandler.EXTRA_HANDOFF_URL, handoffUrl);
        assertFalse(IntentHandler.isIntentFromHandoff(browsableMain));
        assertNull(IntentHandler.getUrlFromIntent(browsableMain));

        // Non-null data URI must take precedence over EXTRA_HANDOFF_URL.
        Intent withData = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        withData.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        withData.putExtra(IntentHandler.EXTRA_HANDOFF_URL, handoffUrl);
        assertFalse(IntentHandler.isIntentFromHandoff(withData));
        assertEquals("https://example.com", IntentHandler.getUrlFromIntent(withData));

        // Non-HTTP(S) schemes in EXTRA_HANDOFF_URL must be rejected even on valid Handoff shape.
        String[] disallowedUrls = {
            "filesystem:http://127.0.0.1:8000/temporary/cached_entry",
            "file:///sdcard/Download/test.html",
            "content://media/external/file/1",
            "blob:https://example.com/1234-5678",
            "data:text/html,<script>alert(1)</script>",
            "javascript:alert(1)",
            "chrome://dino/"
        };
        for (String disallowedUrl : disallowedUrls) {
            Intent disallowedIntent = new Intent();
            disallowedIntent.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
            disallowedIntent.putExtra(IntentHandler.EXTRA_HANDOFF_URL, disallowedUrl);
            assertNull(
                    "Disallowed Handoff URL should return null: " + disallowedUrl,
                    IntentHandler.getUrlFromIntent(disallowedIntent));
        }
    }

    @Test
    public void testShouldIgnoreIntent_NestedSchemesUntrustedRejectedTrustedAllowed() {
        lenient().doReturn(true).when(mExternalIntentUrlCheckerNativeMock).validateUrl(any());

        Intent untrustedFilesystem =
                new Intent(
                        Intent.ACTION_VIEW,
                        Uri.parse("filesystem:https://www.google.com/temporary/cached_entry"));
        assertTrue(IntentHandler.shouldIgnoreIntent(untrustedFilesystem, null));

        Intent untrustedBlob =
                new Intent(Intent.ACTION_VIEW, Uri.parse("blob:https://www.google.com/1234-5678"));
        assertTrue(IntentHandler.shouldIgnoreIntent(untrustedBlob, null));

        Intent trustedFilesystem =
                new Intent(
                        Intent.ACTION_VIEW,
                        Uri.parse("filesystem:https://www.google.com/temporary/cached_entry"));
        trustedFilesystem.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(trustedFilesystem);
        assertFalse(IntentHandler.shouldIgnoreIntent(trustedFilesystem, null));

        Intent trustedBlob =
                new Intent(Intent.ACTION_VIEW, Uri.parse("blob:https://www.google.com/1234-5678"));
        trustedBlob.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(trustedBlob);
        assertFalse(IntentHandler.shouldIgnoreIntent(trustedBlob, null));
    }

    @Test
    public void testGetGlicConversationId() {
        Context context = ContextUtils.getApplicationContext();

        assertNull(IntentHandler.getGlicConversationId(null));
        assertNull(IntentHandler.getGlicConversationId(new Intent(Intent.ACTION_VIEW)));

        // Untrusted intent with EXTRA_CONVERSATION_ID and non-Chrome appId should return null.
        Intent untrustedIntent = new Intent(Intent.ACTION_VIEW);
        untrustedIntent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_123");
        untrustedIntent.putExtra(Browser.EXTRA_APPLICATION_ID, "com.example.otherapp");
        assertNull(IntentHandler.getGlicConversationId(untrustedIntent));

        // Untrusted intent with EXTRA_CONVERSATION_ID and Chrome's appId
        // (wasIntentSenderChrome
        // is false because it lacks trusted extras) should return null.
        Intent chromeAppIdIntent = new Intent(Intent.ACTION_VIEW);
        chromeAppIdIntent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_123");
        chromeAppIdIntent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        assertNull(IntentHandler.getGlicConversationId(chromeAppIdIntent));

        // Trusted intent from Chrome with EXTRA_CONVERSATION_ID should return the conversation
        // ID.
        try {
            IntentUtils.setForceIsTrustedIntentForTesting(true);
            Intent trustedIntent = new Intent(Intent.ACTION_VIEW);
            trustedIntent.putExtra(GlicIntentConstants.EXTRA_CONVERSATION_ID, "conv_123");
            trustedIntent.setPackage(context.getPackageName());
            assertEquals("conv_123", IntentHandler.getGlicConversationId(trustedIntent));
        } finally {
            IntentUtils.setForceIsTrustedIntentForTesting(false);
        }
    }

    private Intent createTabGroupIntent(boolean isIncognito, boolean isTrusted) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        ArrayList<Map.Entry<Integer, String>> tabIdsToUrls = new ArrayList<>();
        tabIdsToUrls.add(new SimpleImmutableEntry<>(1, "http://google.com"));
        TabGroupMetadata metadata =
                new TabGroupMetadata(
                        /* selectedTabId= */ 1,
                        /* sourceWindowId= */ 0,
                        /* tabGroupId= */ TabGroupId.generateNew(),
                        tabIdsToUrls,
                        /* tabGroupColor= */ 0,
                        /* tabGroupTitle= */ "Title",
                        /* mhtmlTabTitle= */ null,
                        /* tabGroupCollapsed= */ false,
                        isIncognito);
        IntentHandler.setTabGroupMetadata(intent, metadata);
        if (isTrusted) {
            intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
            IntentUtils.addTrustedIntentExtras(intent);
        }
        return intent;
    }

    private Intent createMultiTabIntent(boolean isIncognito, boolean isTrusted) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        ArrayList<Integer> tabIds = new ArrayList<>();
        tabIds.add(1);
        ArrayList<String> urls = new ArrayList<>();
        urls.add("http://google.com");
        MultiTabMetadata metadata =
                MultiTabMetadata.createForTesting(tabIds, urls, new boolean[] {false}, isIncognito);
        IntentHandler.setMultiTabMetadata(intent, metadata);
        if (isTrusted) {
            intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
            IntentUtils.addTrustedIntentExtras(intent);
        }
        return intent;
    }

    @Test
    public void testIsActorBringToFrontIntent() {
        Context context = ContextUtils.getApplicationContext();

        assertFalse(IntentHandler.isActorBringToFrontIntent(null));

        Intent intent = new Intent(Intent.ACTION_VIEW);
        assertFalse(IntentHandler.isActorBringToFrontIntent(intent));

        // Untrusted intents with Actor extras should be rejected.
        intent.putExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, true);
        assertFalse(IntentHandler.isActorBringToFrontIntent(intent));
        intent.setPackage(context.getPackageName());
        assertFalse(IntentHandler.isActorBringToFrontIntent(intent));

        IntentUtils.addTrustedIntentExtras(intent);
        assertTrue(IntentHandler.isActorBringToFrontIntent(intent));

        intent = new Intent(Intent.ACTION_VIEW);
        intent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, 123);
        assertFalse(IntentHandler.isActorBringToFrontIntent(intent));
        intent.setPackage(context.getPackageName());
        assertFalse(IntentHandler.isActorBringToFrontIntent(intent));

        IntentUtils.addTrustedIntentExtras(intent);
        assertTrue(IntentHandler.isActorBringToFrontIntent(intent));
    }

    @Test
    public void testGetBringTabToFrontId_ActorNotification() {
        Intent actorIntent = new Intent(Intent.ACTION_VIEW);
        actorIntent.putExtra(ActorNotificationFactory.EXTRA_SHOW_ACTOR_CONTROL, true);
        actorIntent.putExtra(NotificationConstants.EXTRA_ACTOR_TASK_ID, 123);

        // Untrusted intent should return INVALID_TAB_ID.
        assertEquals(
                "Untrusted intent should return INVALID_TAB_ID.",
                Tab.INVALID_TAB_ID,
                IntentHandler.getBringTabToFrontId(actorIntent));

        actorIntent.setPackage(ContextUtils.getApplicationContext().getPackageName());

        // Trusted intent should resolve dynamically when explicit tab ID is invalid.
        IntentUtils.addTrustedIntentExtras(actorIntent);

        Profile profile = mock(Profile.class);
        ProfileManager.setLastUsedProfileForTesting(profile);
        ActorKeyedService actorKeyedService = mock(ActorKeyedService.class);
        ActorKeyedServiceFactory.setForTesting(actorKeyedService);

        ActorTask task = mock(ActorTask.class);
        when(actorKeyedService.getTask(123)).thenReturn(task);
        when(task.getTargetTabId()).thenReturn(789);

        assertEquals(
                "Should resolve tab ID dynamically for trusted actor notification intent.",
                789,
                IntentHandler.getBringTabToFrontId(actorIntent));

        // Live task tab should override a stale stamped tab ID.
        actorIntent.putExtra(IntentHandler.BRING_TAB_TO_FRONT_EXTRA, 42);
        IntentUtils.addTrustedIntentExtras(actorIntent);
        assertEquals(
                "Live task tab ID should override stamped tab ID.",
                789,
                IntentHandler.getBringTabToFrontId(actorIntent));

        // When the live task exists but has no target tab ID, fall back to the stamped tab ID.
        when(task.getTargetTabId()).thenReturn(Tab.INVALID_TAB_ID);
        assertEquals(
                "Should fall back to stamped tab ID when live task has INVALID_TAB_ID.",
                42,
                IntentHandler.getBringTabToFrontId(actorIntent));

        // When the live task is gone, fall back to the stamped tab ID.
        when(actorKeyedService.getTask(123)).thenReturn(null);
        assertEquals(
                "Should fall back to stamped tab ID when task is gone.",
                42,
                IntentHandler.getBringTabToFrontId(actorIntent));

        ActorKeyedServiceFactory.setForTesting(null);
    }

    @Test
    public void testGetHandoffPageContext() {
        assertNull(IntentHandler.getHandoffPageContext(null));

        byte[] expectedBytes = new byte[] {10, 20, 30, 40};
        String encoded = Base64.encodeToString(expectedBytes, Base64.NO_WRAP);

        // Missing EXTRA_INVOKED_FROM_HANDOFF.
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.putExtra(IntentHandler.EXTRA_HANDOFF_URL, "https://example.com");
        intent.putExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT, encoded);
        assertNull(IntentHandler.getHandoffPageContext(intent));

        // Missing EXTRA_HANDOFF_URL.
        Intent missingUrlIntent = new Intent(Intent.ACTION_VIEW);
        missingUrlIntent.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        missingUrlIntent.putExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT, encoded);
        assertNull(IntentHandler.getHandoffPageContext(missingUrlIntent));

        // Non-null data URI is rejected by isIntentFromHandoff().
        Intent withDataIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://example.com"));
        withDataIntent.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        withDataIntent.putExtra(IntentHandler.EXTRA_HANDOFF_URL, "https://example.com");
        withDataIntent.putExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT, encoded);
        assertNull(IntentHandler.getHandoffPageContext(withDataIntent));

        // CATEGORY_BROWSABLE is rejected by isIntentFromHandoff().
        Intent browsableIntent = new Intent(Intent.ACTION_MAIN);
        browsableIntent.addCategory(Intent.CATEGORY_BROWSABLE);
        browsableIntent.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        browsableIntent.putExtra(IntentHandler.EXTRA_HANDOFF_URL, "https://example.com");
        browsableIntent.putExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT, encoded);
        assertNull(IntentHandler.getHandoffPageContext(browsableIntent));

        // Non-HTTP(S) Handoff URLs are rejected by getUrlForHandoff().
        for (String disallowedUrl :
                new String[] {"file:///sdcard/test.html", "javascript:alert(1)"}) {
            Intent disallowedUrlIntent = new Intent();
            disallowedUrlIntent.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
            disallowedUrlIntent.putExtra(IntentHandler.EXTRA_HANDOFF_URL, disallowedUrl);
            disallowedUrlIntent.putExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT, encoded);
            assertNull(
                    "Disallowed Handoff URL should return null: " + disallowedUrl,
                    IntentHandler.getHandoffPageContext(disallowedUrlIntent));
        }

        // Valid Handoff intent with PageContext.
        intent.putExtra(IntentHandler.EXTRA_INVOKED_FROM_HANDOFF, true);
        assertArrayEquals(expectedBytes, IntentHandler.getHandoffPageContext(intent));

        // Malformed Base64 string.
        intent.putExtra(IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT, "!!!not-base64!!!");
        assertNull(IntentHandler.getHandoffPageContext(intent));

        // Exact upper-bound payload (4096 bytes) succeeds.
        byte[] maxBytes = new byte[4096];
        maxBytes[0] = 42;
        intent.putExtra(
                IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT,
                Base64.encodeToString(maxBytes, Base64.NO_WRAP));
        assertArrayEquals(maxBytes, IntentHandler.getHandoffPageContext(intent));

        // Oversized payload (4097 bytes, 5464 Base64 chars) rejected by post-decode byte check.
        byte[] oversizedBytes = new byte[4097];
        intent.putExtra(
                IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT,
                Base64.encodeToString(oversizedBytes, Base64.NO_WRAP));
        assertNull(IntentHandler.getHandoffPageContext(intent));

        // Oversized Base64 string (4099 bytes, 5468 Base64 chars > 5464) rejected pre-decode.
        byte[] oversizedBase64Bytes = new byte[4099];
        intent.putExtra(
                IntentHandler.EXTRA_HANDOFF_PAGE_CONTEXT,
                Base64.encodeToString(oversizedBase64Bytes, Base64.NO_WRAP));
        assertNull(IntentHandler.getHandoffPageContext(intent));
    }

    private static void markTrusted(Context context, Intent intent) {
        intent.setPackage(context.getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
    }

    private static void assertTrustedIncognitoWindowBase(
            Context context, Intent intent, int expectedFlags) {
        assertNotNull(intent);
        assertEquals(
                new ComponentName(context, ChromeLauncherActivity.class), intent.getComponent());
        assertEquals(expectedFlags, intent.getFlags());
        assertTrue(intent.getBooleanExtra(BrowserIntentUtils.EXTRA_PREFER_NEW, false));
        assertTrue(
                intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_WINDOW, false));
        assertTrue(IntentHandler.wasIntentSenderChrome(intent));
    }

    private static Intent assertRedirectsToBlank(Context context, Intent source) {
        Intent intent = IntentHandler.createTrustedRedirectToIncognitoWindowIntent(context, source);
        assertTrustedIncognitoWindowBase(
                context,
                intent,
                Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        assertNull(intent.getAction());
        assertNull(intent.getData());
        assertFalse(intent.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        return intent;
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRedirectToIncognitoWindow_untrustedViewIntentRebuiltWithoutCloning() {
        mShadowPowerManager.turnScreenOn(true);
        Context context = ApplicationProvider.getApplicationContext();
        Intent source = new Intent(Intent.ACTION_VIEW, Uri.parse(GOOGLE_URL));
        source.setPackage("com.example.untrusted");
        source.putExtra("org.example.EXTRA", "value");
        source.addFlags(
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_LAUNCH_ADJACENT);

        Intent result = IntentHandler.createTrustedRedirectToIncognitoWindowIntent(context, source);

        assertTrustedIncognitoWindowBase(
                context,
                result,
                Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        assertEquals(Intent.ACTION_VIEW, result.getAction());
        assertEquals(Uri.parse(GOOGLE_URL), result.getData());
        assertTrue(result.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        assertEquals(context.getPackageName(), result.getStringExtra(Browser.EXTRA_APPLICATION_ID));
        assertTrue(
                result.getBooleanExtra(
                        IntentHandler.EXTRA_REDIRECTED_FROM_UNTRUSTED_INTENT, false));
        assertEquals(
                Integer.valueOf(TabLaunchType.FROM_EXTERNAL_APP),
                IntentHandler.getTabLaunchType(result));
        assertNull(result.getPackage());
        assertFalse(result.hasExtra("org.example.EXTRA"));
        assertFalse(ProfileTokenUtils.hasProfileToken(result));

        LoadUrlParams params = IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, result, 0);
        assertTrue(params.getInitiatorOrigin().isOpaque());
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRedirectToIncognitoWindow_unwrapsGoogleChromeNavigateUrl() {
        mShadowPowerManager.turnScreenOn(true);
        Context context = ApplicationProvider.getApplicationContext();
        Intent source =
                new Intent(
                        Intent.ACTION_VIEW, Uri.parse("googlechrome://navigate?url=" + GOOGLE_URL));

        Intent result = IntentHandler.createTrustedRedirectToIncognitoWindowIntent(context, source);

        assertNotNull(result);
        assertEquals(Uri.parse(GOOGLE_URL), result.getData());
        assertTrue(
                result.getBooleanExtra(
                        IntentHandler.EXTRA_REDIRECTED_FROM_UNTRUSTED_INTENT, false));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRedirectToIncognitoWindow_rejectedOrEmptyUrlReturnsNull() {
        mShadowPowerManager.turnScreenOn(true);
        Context context = ApplicationProvider.getApplicationContext();
        // Representative shouldIgnoreIntent() rejection plus non-null data resolving to empty.
        for (Uri uri :
                new Uri[] {
                    Uri.parse("chrome://settings"),
                    Uri.EMPTY,
                    Uri.parse("   "),
                    Uri.parse("googlechrome://navigate?url="),
                }) {
            assertNull(
                    "Expected null for URI: " + uri,
                    IntentHandler.createTrustedRedirectToIncognitoWindowIntent(
                            context, new Intent(Intent.ACTION_VIEW, uri)));
        }

        Intent trustedJs = new Intent(Intent.ACTION_VIEW, Uri.parse("javascript:alert(1)"));
        markTrusted(context, trustedJs);
        assertNull(IntentHandler.createTrustedRedirectToIncognitoWindowIntent(context, trustedJs));

        mShadowPowerManager.turnScreenOn(false);
        assertNull(
                IntentHandler.createTrustedRedirectToIncognitoWindowIntent(
                        context, new Intent(Intent.ACTION_VIEW, Uri.parse(GOOGLE_URL))));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRedirectToIncognitoWindow_blankFallbackIntents() {
        mShadowPowerManager.turnScreenOn(true);
        Context context = ApplicationProvider.getApplicationContext();
        Intent fromHistory = new Intent(Intent.ACTION_VIEW, Uri.parse(GOOGLE_URL));
        fromHistory.addFlags(Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY);
        for (Intent source :
                new Intent[] {
                    null,
                    new Intent(Intent.ACTION_MAIN),
                    new Intent(Intent.ACTION_SEND, Uri.parse(GOOGLE_URL)),
                    new Intent(Intent.ACTION_VIEW),
                    fromHistory,
                }) {
            assertRedirectsToBlank(context, source);
        }

        mShadowPowerManager.turnScreenOn(false);
        assertRedirectsToBlank(context, new Intent(Intent.ACTION_MAIN));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRedirectToIncognitoWindow_trustedSourcePreservesOriginAndProfileToken() {
        mShadowPowerManager.turnScreenOn(true);
        Context context = ApplicationProvider.getApplicationContext();
        Profile profile = mock(Profile.class);
        when(profile.getBaseName()).thenReturn("Default");

        Intent trusted = new Intent(Intent.ACTION_VIEW, Uri.parse("chrome://settings"));
        trusted.setPackage(context.getPackageName());
        trusted.putExtra("org.example.EXTRA", "drop-me");
        ProfileTokenUtils.addProfileToIntent(profile, trusted);
        String expectedToken = ProfileTokenUtils.getProfileToken(trusted);

        Intent result =
                IntentHandler.createTrustedRedirectToIncognitoWindowIntent(context, trusted);

        assertNotNull(result);
        assertEquals(Uri.parse("chrome://settings"), result.getData());
        assertTrue(result.getBooleanExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        assertEquals(context.getPackageName(), result.getStringExtra(Browser.EXTRA_APPLICATION_ID));
        assertEquals(expectedToken, ProfileTokenUtils.getProfileToken(result));
        assertFalse(result.hasExtra("org.example.EXTRA"));
        assertFalse(
                result.getBooleanExtra(
                        IntentHandler.EXTRA_REDIRECTED_FROM_UNTRUSTED_INTENT, false));
        assertNull(
                IntentHandler.createLoadUrlParamsForIntent("chrome://settings", result, 0)
                        .getInitiatorOrigin());

        Intent fromHistory = new Intent(Intent.ACTION_VIEW, Uri.parse(GOOGLE_URL));
        fromHistory.setPackage(context.getPackageName());
        fromHistory.addFlags(Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY);
        ProfileTokenUtils.addProfileToIntent(profile, fromHistory);
        Intent historyResult = assertRedirectsToBlank(context, fromHistory);
        assertEquals(expectedToken, ProfileTokenUtils.getProfileToken(historyResult));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRedirectToIncognitoWindow_tabMetadataIntents() {
        mShadowPowerManager.turnScreenOn(true);
        Context context = ApplicationProvider.getApplicationContext();

        Intent multiTab = createMultiTabIntent(/* isIncognito= */ false, /* isTrusted= */ true);
        multiTab.setData(Uri.parse("javascript:alert(1)"));
        assertRedirectsToBlank(context, multiTab);

        Intent tabGroup = createTabGroupIntent(/* isIncognito= */ false, /* isTrusted= */ true);
        tabGroup.setData(Uri.parse("javascript:alert(1)"));
        assertRedirectsToBlank(context, tabGroup);

        Intent allInvalidMultiTab = new Intent(Intent.ACTION_VIEW, Uri.parse(GOOGLE_URL));
        IntentHandler.setMultiTabMetadata(
                allInvalidMultiTab,
                MultiTabMetadata.createForTesting(
                        new ArrayList<>(List.of(1)),
                        new ArrayList<>(List.of("javascript:alert(1)")),
                        new boolean[] {false},
                        /* isIncognito= */ false));
        markTrusted(context, allInvalidMultiTab);
        assertNull(
                IntentHandler.createTrustedRedirectToIncognitoWindowIntent(
                        context, allInvalidMultiTab));
    }

    @Test
    @Feature({"Android-AppBase"})
    public void testRedirectToIncognitoWindow_untrustedTagPersistsAndFailsClosed() {
        mShadowPowerManager.turnScreenOn(true);
        Context context = ApplicationProvider.getApplicationContext();

        // Untrusted-origin redirects still enforce hop-2 screen-off checks.
        Intent redirected =
                IntentHandler.createTrustedRedirectToIncognitoWindowIntent(
                        context, new Intent(Intent.ACTION_VIEW, Uri.parse(GOOGLE_URL)));
        assertFalse(IntentHandler.shouldIgnoreIntent(redirected, context));
        mShadowPowerManager.turnScreenOn(false);
        assertTrue(IntentHandler.shouldIgnoreIntent(redirected, context));

        // Re-redirecting an already-tagged trusted intent preserves the tag.
        mShadowPowerManager.turnScreenOn(true);
        Intent alreadyTagged = new Intent(Intent.ACTION_VIEW, Uri.parse(GOOGLE_URL));
        alreadyTagged.putExtra(IntentHandler.EXTRA_REDIRECTED_FROM_UNTRUSTED_INTENT, true);
        markTrusted(context, alreadyTagged);
        Intent reRedirected =
                IntentHandler.createTrustedRedirectToIncognitoWindowIntent(context, alreadyTagged);
        assertTrue(
                reRedirected.getBooleanExtra(
                        IntentHandler.EXTRA_REDIRECTED_FROM_UNTRUSTED_INTENT, false));

        // A throwing extra read fails closed to an opaque initiator origin.
        IntentUtils.setForceIsTrustedIntentForTesting(true);
        Intent throwingIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse(GOOGLE_URL)) {
                    @Override
                    public boolean getBooleanExtra(String name, boolean defaultValue) {
                        throw new BadParcelableException("boom");
                    }
                };
        assertTrue(
                IntentHandler.createLoadUrlParamsForIntent(GOOGLE_URL, throwingIntent, 0)
                        .getInitiatorOrigin()
                        .isOpaque());
    }
}
