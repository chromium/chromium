// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarkswidget;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.PendingIntent;
import android.appwidget.AppWidgetManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import com.google.android.apps.chrome.appwidget.bookmarks.BookmarkThumbnailWidgetProvider;

import org.chromium.base.IntentUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.FakeBookmarkModel;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.webapps.ShortcutSource;
import org.chromium.url.GURL;

@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkWidgetProxyTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private BookmarkModel mMockBookmarkModel;
    @Mock private ChromeBrowserInitializer mChromeBrowserInitializer;

    private FakeBookmarkModel mBookmarkModel;
    private BookmarkId mHttpsBookmarkId;
    private BookmarkId mHttpBookmarkId;

    @Before
    public void setUp() {
        when(mChromeBrowserInitializer.isFullBrowserInitialized()).thenReturn(true);
        ChromeBrowserInitializer.setForTesting(mChromeBrowserInitializer);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        mBookmarkModel = FakeBookmarkModel.createModel();
        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        mHttpsBookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getMobileFolderId(),
                        /* index= */ 0,
                        "Google",
                        new GURL("https://www.google.com/"));
        mHttpBookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getMobileFolderId(),
                        /* index= */ 1,
                        "Example",
                        new GURL("http://example.com/path"));
    }

    @Test
    public void testCreateBookmarkProxyLaunchIntent_NotTrusted() {
        Context context = ApplicationProvider.getApplicationContext();
        PendingIntent pendingIntent = BookmarkWidgetProxy.createBookmarkProxyLaunchIntent(context);

        Intent intent = Shadows.shadowOf(pendingIntent).getSavedIntent();
        assertFalse(
                "Bookmark widget intent should not be trusted since it is mutable.",
                IntentUtils.isTrustedIntentFromSelf(intent));

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            boolean isMutableFlag =
                    (Shadows.shadowOf(pendingIntent).getFlags() & PendingIntent.FLAG_MUTABLE) != 0;
            assertTrue(isMutableFlag);
        } else {
            boolean isImmutableFlag =
                    (Shadows.shadowOf(pendingIntent).getFlags() & PendingIntent.FLAG_IMMUTABLE)
                            != 0;
            assertFalse(isImmutableFlag);
        }
    }

    @Test
    public void testOnCreate_SafeHttpsUrl_TrustedAndSanitized() {
        // The upper case host checks that the model's canonical URL is forwarded.
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://WWW.GOOGLE.COM"));
        intent.putExtra(
                IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
        intent.putExtra("attacker_extra_key", "attacker_extra_value");

        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertEquals(Intent.ACTION_VIEW, nextIntent.getAction());
        assertEquals(Uri.parse("https://www.google.com/"), nextIntent.getData());
        assertTrue(nextIntent.hasCategory(Intent.CATEGORY_BROWSABLE));
        assertEquals(
                ShortcutSource.BOOKMARK_NAVIGATOR_WIDGET,
                nextIntent.getIntExtra(WebappConstants.EXTRA_SOURCE, ShortcutSource.UNKNOWN));
        assertTrue(
                nextIntent.getBooleanExtra(
                        WebappConstants.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB, false));
        assertEquals(
                mHttpsBookmarkId.toString(),
                nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertNull(
                "Attacker injected extras should not be propagated.",
                nextIntent.getStringExtra("attacker_extra_key"));
        assertTrue(
                "Safe bookmark URL should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_SafeHttpUrl_Trusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("http://example.com/path"));
        intent.putExtra(
                IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpBookmarkId.toString());
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertEquals(Intent.ACTION_VIEW, nextIntent.getAction());
        assertEquals(Uri.parse("http://example.com/path"), nextIntent.getData());
        assertEquals(
                mHttpBookmarkId.toString(),
                nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertTrue(
                "HTTP URL should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_EmptyUrl_LaunchesChromeMain() {
        Intent intent = new Intent();
        intent.putExtra(
                IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertEquals(Intent.ACTION_MAIN, nextIntent.getAction());
        assertTrue(nextIntent.hasCategory(Intent.CATEGORY_LAUNCHER));
        assertEquals(
                ShortcutSource.BOOKMARK_NAVIGATOR_WIDGET,
                nextIntent.getIntExtra(WebappConstants.EXTRA_SOURCE, ShortcutSource.UNKNOWN));
        assertTrue(
                "Empty bookmark launch should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertNull(
                "Bookmark ID extra should be stripped from empty launches.",
                nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_AboutBlank_Trusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("about:blank"));
        intent.putExtra(
                IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertTrue(
                "about:blank URL should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertNull(
                "Bookmark ID extra should be stripped from about:blank launches.",
                nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ChromeNativeRecentTabs_Trusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("chrome-native://recent-tabs/"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertTrue(
                "chrome-native recent-tabs URL should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ChromeNativeBookmarks_Trusted() {
        Intent intent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("chrome-native://bookmarks/folder/1"));
        intent.putExtra(
                IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertTrue(
                "chrome-native bookmarks URL should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertNull(
                "Bookmark ID extra should be stripped from chrome-native:// launches.",
                nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ChromeNativeDownloads_Trusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("chrome-native://downloads/"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertTrue(
                "chrome-native downloads URL should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ChromeNativeHistory_Trusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("chrome-native://history/"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertTrue(
                "chrome-native history URL should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_UnsafeChromeVersionUrl_NotLaunched() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("chrome://version/"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull(
                "Unsafe chrome://version URL should not trigger ChromeLauncherActivity.",
                nextIntent);
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_UnsafeChromeFlagsUrl_NotLaunched() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("chrome://flags/"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull(
                "Unsafe chrome://flags URL should not trigger ChromeLauncherActivity.", nextIntent);
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_UnsafeChromeNetInternalsUrl_NotLaunched() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("chrome://net-internals/"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull(
                "Unsafe chrome://net-internals URL should not trigger ChromeLauncherActivity.",
                nextIntent);
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_UnsafeJavascriptUrl_NotLaunched() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("javascript:alert(1)"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull("Javascript URL scheme should not trigger ChromeLauncherActivity.", nextIntent);
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_UnsafeFileUrl_NotLaunched() {
        Intent intent =
                new Intent(
                        Intent.ACTION_VIEW,
                        Uri.parse("file:///data/data/com.android.chrome/databases"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull("file:// URL scheme should not trigger ChromeLauncherActivity.", nextIntent);
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_UnsafeContentUrl_NotLaunched() {
        Intent intent =
                new Intent(
                        Intent.ACTION_VIEW, Uri.parse("content://media/external/images/media/1"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull("content:// URL scheme should not trigger ChromeLauncherActivity.", nextIntent);
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_UnsafeAboutUrl_NotLaunched() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("about:config"));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull("Non-blank about: URLs should not trigger ChromeLauncherActivity.", nextIntent);
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_AllowedUrls_Launched() {
        assertUrlLaunchesTrusted(
                "chrome-native://newtab/",
                "chrome-native newtab URL should launch a trusted ChromeLauncherActivity intent.");

        // Accepting this is deliberate: chrome-native is a registered standard scheme, so GURL
        // canonicalizes the host to lower case and the navigation resolves to the same native
        // page. Matching the allowlist case-insensitively keeps this validation and GURL in
        // agreement.
        assertUrlLaunchesTrusted(
                "CHROME-NATIVE://BOOKMARKS/",
                "Upper case chrome-native bookmarks URL is intentionally accepted, because the"
                        + " host is canonicalized to lower case.");
    }

    @Test
    public void testOnCreate_DisallowedUrls_NotLaunched() {
        // The pdf host, whose "link?url=" parameter smuggles a nested navigation.
        assertUrlIgnored(
                "chrome-native://pdf/link?url=file%3A%2F%2F%2Fdata%2Fdata"
                        + "%2Forg.chromium.chrome%2Ffiles%2Fprivate_canary.pdf",
                "chrome-native pdf host smuggling a file:// URL should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native://pdf/link?url=http%3A%2F%2Fevil.test%2Fsecret.pdf",
                "chrome-native pdf host smuggling an http:// URL should not trigger"
                        + " ChromeLauncherActivity.");

        // Real chrome-native hosts that the widget never links to.
        assertUrlIgnored(
                "chrome-native://settings/",
                "chrome-native settings URL should not trigger ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native://explore/",
                "chrome-native explore URL should not trigger ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native://unknown-host/",
                "Unknown chrome-native host should not trigger ChromeLauncherActivity.");

        // Authority spoofing: credentials, ports and escapes that make the authority something
        // other than a bare literal host.
        assertUrlIgnored(
                "chrome-native://user:pass@bookmarks/",
                "chrome-native URL carrying credentials should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native://bookmarks@pdf/",
                "chrome-native URL whose real host is pdf should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native://pdf@bookmarks/",
                "chrome-native URL whose real host is the allowed bookmarks host should still not"
                        + " trigger ChromeLauncherActivity, because its authority is not a bare"
                        + " host.");
        assertUrlIgnored(
                "chrome-native://bookmarks:8080/",
                "chrome-native URL specifying a port should not trigger ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native://bookmarks:/",
                "chrome-native URL with a trailing empty port should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native://bookmarks:abc/",
                "chrome-native URL with a non-numeric port should not trigger"
                        + " ChromeLauncherActivity.");
        // Uri decodes the host, so the allowlist check alone would match "bookmarks" here. Only
        // comparing against the encoded authority rejects it.
        assertUrlIgnored(
                "chrome-native://%62ookmarks/",
                "chrome-native URL with a percent-encoded host should not trigger"
                        + " ChromeLauncherActivity.");

        // Malformed or opaque URIs, which have no host at all.
        assertUrlIgnored(
                "chrome-native:/\\bookmarks",
                "chrome-native URL using a backslash instead of a second slash should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native:bookmarks",
                "Opaque chrome-native URL should not trigger ChromeLauncherActivity.");
        assertUrlIgnored(
                "chrome-native:///",
                "chrome-native URL without a host should not trigger ChromeLauncherActivity.");
        assertUrlIgnored(
                "https:www.google.com",
                "Opaque https URL should not trigger ChromeLauncherActivity.");
        assertUrlIgnored(
                "http:///path",
                "http URL without a host should not trigger ChromeLauncherActivity.");
    }

    @Test
    public void testOnCreate_RejectedHttpUrls_NotLaunched() {
        assertUrlIgnoredWithBookmarkId(
                "https://attacker.example/transfer",
                "999",
                "Unbookmarked HTTPS URL should not trigger ChromeLauncherActivity with trusted"
                        + " extras.");
        assertUrlIgnored(
                "http://example.com/path",
                "HTTP URL without EXTRA_PAGE_TRANSITION_BOOKMARK_ID should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnoredWithBookmarkId(
                "https://www.google.com/",
                mHttpBookmarkId.toString(),
                "HTTP(S) URL whose bookmark ID belongs to a different URL should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnoredWithBookmarkId(
                "https://www.google.com/",
                mBookmarkModel.getMobileFolderId().toString(),
                "HTTP(S) URL referencing a folder bookmark ID should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnoredWithBookmarkId(
                "https://www.google.com/",
                "not-a-bookmark-id",
                "HTTP(S) URL with malformed bookmark ID should not trigger"
                        + " ChromeLauncherActivity.");
        assertUrlIgnoredWithBookmarkId(
                "https://attacker.example/reading",
                new BookmarkId(999L, BookmarkType.READING_LIST).toString(),
                "Unbookmarked URL with a Reading List ID should not trigger"
                        + " ChromeLauncherActivity.");
    }

    @Test
    public void testOnCreate_PartnerAndReadingListBookmarks_Trusted() {
        BookmarkId partnerId =
                mBookmarkModel.addPartnerBookmarkItem("Partner", new GURL("https://partner.test/"));
        BookmarkId readingListId =
                mBookmarkModel.addToReadingList(
                        mBookmarkModel.getDefaultReadingListFolder(),
                        "Article",
                        new GURL("https://reading.test/article"));

        for (BookmarkId bookmarkId : new BookmarkId[] {partnerId, readingListId}) {
            String url = mBookmarkModel.getBookmarkById(bookmarkId).getUrl().getSpec();
            Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
            intent.putExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, bookmarkId.toString());

            BookmarkWidgetProxy activity =
                    Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

            Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(nextIntent);
            assertEquals(Uri.parse(url), nextIntent.getData());
            assertEquals(
                    bookmarkId.toString(),
                    nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
            assertTrue(IntentUtils.isTrustedIntentFromSelf(nextIntent));
            assertTrue(activity.isFinishing());
        }
    }

    @Test
    public void testOnCreate_ReadingListShiftedId_BookmarkedUrl_LaunchesTrustedWithoutBookmarkId() {
        BookmarkId firstReadingListId =
                mBookmarkModel.addToReadingList(
                        mBookmarkModel.getDefaultReadingListFolder(),
                        "First",
                        new GURL("https://reading.test/first"));
        mBookmarkModel.addToReadingList(
                mBookmarkModel.getDefaultReadingListFolder(),
                "Second",
                new GURL("https://reading.test/second"));
        BookmarkId missingReadingListId = new BookmarkId(999L, BookmarkType.READING_LIST);

        for (BookmarkId shiftedId : new BookmarkId[] {missingReadingListId, firstReadingListId}) {
            Intent intent =
                    new Intent(Intent.ACTION_VIEW, Uri.parse("https://reading.test/second"));
            intent.putExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, shiftedId.toString());

            BookmarkWidgetProxy activity =
                    Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

            Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(nextIntent);
            assertEquals(Uri.parse("https://reading.test/second"), nextIntent.getData());
            assertNull(nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
            assertTrue(IntentUtils.isTrustedIntentFromSelf(nextIntent));
            assertTrue(activity.isFinishing());
        }
    }

    @Test
    public void testOnCreate_ChangeFolder_InactiveWidgetId_Ignored() {
        int inactiveWidgetId = 9876;
        BookmarkWidgetServiceImpl.deleteWidgetState(inactiveWidgetId);

        Intent intent = new Intent(BookmarkWidgetServiceImpl.getChangeFolderAction());
        intent.putExtra(AppWidgetManager.EXTRA_APPWIDGET_ID, inactiveWidgetId);
        intent.putExtra(
                BookmarkWidgetServiceImpl.EXTRA_FOLDER_ID,
                mBookmarkModel.getMobileFolderId().toString());

        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        assertNull(
                "changeFolder with inactive widgetId should not write widgetState prefs.",
                BookmarkWidgetServiceImpl.getWidgetState(inactiveWidgetId)
                        .getString(BookmarkWidgetServiceImpl.PREF_CURRENT_FOLDER, null));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ChangeFolder_MalformedFolderId_Ignored() {
        Context context = ApplicationProvider.getApplicationContext();
        int activeWidgetId =
                Shadows.shadowOf(AppWidgetManager.getInstance(context))
                        .createWidget(
                                BookmarkThumbnailWidgetProvider.class, R.layout.bookmark_widget);
        BookmarkWidgetServiceImpl.deleteWidgetState(activeWidgetId);

        Intent intent = new Intent(BookmarkWidgetServiceImpl.getChangeFolderAction());
        intent.putExtra(AppWidgetManager.EXTRA_APPWIDGET_ID, activeWidgetId);
        intent.putExtra(BookmarkWidgetServiceImpl.EXTRA_FOLDER_ID, "../../evil-folder");

        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        assertNull(
                "changeFolder with malformed folderId should not write widgetState prefs.",
                BookmarkWidgetServiceImpl.getWidgetState(activeWidgetId)
                        .getString(BookmarkWidgetServiceImpl.PREF_CURRENT_FOLDER, null));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ChangeFolder_ActiveWidgetAndValidFolder_UpdatesPrefs() {
        Context context = ApplicationProvider.getApplicationContext();
        int activeWidgetId =
                Shadows.shadowOf(AppWidgetManager.getInstance(context))
                        .createWidget(
                                BookmarkThumbnailWidgetProvider.class, R.layout.bookmark_widget);
        BookmarkWidgetServiceImpl.deleteWidgetState(activeWidgetId);
        String mobileFolderId = mBookmarkModel.getMobileFolderId().toString();

        Intent intent = new Intent(BookmarkWidgetServiceImpl.getChangeFolderAction());
        intent.putExtra(AppWidgetManager.EXTRA_APPWIDGET_ID, activeWidgetId);
        intent.putExtra(BookmarkWidgetServiceImpl.EXTRA_FOLDER_ID, mobileFolderId);

        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        assertEquals(
                mobileFolderId,
                BookmarkWidgetServiceImpl.getWidgetState(activeWidgetId)
                        .getString(BookmarkWidgetServiceImpl.PREF_CURRENT_FOLDER, null));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ColdStart_BrowserOrProfileNotInitialized_LaunchesUntrustedView() {
        FirstRunStatus.setFirstRunFlowComplete(true);
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        // Full browser initialization not finished.
        when(mChromeBrowserInitializer.isFullBrowserInitialized()).thenReturn(false);
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();
        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "https://www.google.com/");
        assertTrue(activity.isFinishing());

        // Browser initialized, but no profile yet.
        when(mChromeBrowserInitializer.isFullBrowserInitialized()).thenReturn(true);
        ProfileManager.resetForTesting();
        activity = Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();
        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "https://www.google.com/");
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ColdStart_BookmarkModelNotLoaded_LaunchesUntrustedView() {
        when(mMockBookmarkModel.isBookmarkModelLoaded()).thenReturn(false);
        BookmarkModel.setInstanceForTesting(mMockBookmarkModel);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        verify(mMockBookmarkModel, never()).getBookmarkById(any());
        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "https://www.google.com/");
        assertTrue(activity.isFinishing());
    }

    @Test
    public void
            testOnCreate_ColdStart_FirstRunNotComplete_LaunchesUntrustedMainWithoutNativeInit() {
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(false);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertEquals(Intent.ACTION_MAIN, nextIntent.getAction());
        assertTrue(nextIntent.hasCategory(Intent.CATEGORY_LAUNCHER));
        assertNull(nextIntent.getData());
        assertNull(nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertFalse(
                "Pre-FRE fallback launch should not attach trusted intent extras.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    private static void assertUntrustedViewLaunch(@Nullable Intent nextIntent, String expectedUrl) {
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertEquals(Intent.ACTION_VIEW, nextIntent.getAction());
        assertEquals(Uri.parse(expectedUrl), nextIntent.getData());
        assertTrue(nextIntent.hasCategory(Intent.CATEGORY_BROWSABLE));
        assertNull(nextIntent.getStringExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertFalse(nextIntent.hasExtra(WebappConstants.EXTRA_SOURCE));
        assertFalse(nextIntent.hasExtra(WebappConstants.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB));
        assertFalse(
                "Fallback launch should not attach trusted intent extras.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
    }

    private void assertUrlLaunchesTrusted(String url, String message) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(message, nextIntent);
        assertEquals(
                message,
                ChromeLauncherActivity.class.getName(),
                nextIntent.getComponent().getClassName());
        assertTrue(message, IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    private void assertUrlIgnored(String url, String message) {
        assertUrlIgnoredWithBookmarkId(url, /* bookmarkId= */ null, message);
    }

    private void assertUrlIgnoredWithBookmarkId(
            String url, @Nullable String bookmarkId, String message) {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
        if (bookmarkId != null) {
            intent.putExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, bookmarkId);
        }
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull(message, nextIntent);
        assertTrue(activity.isFinishing());
    }
}
