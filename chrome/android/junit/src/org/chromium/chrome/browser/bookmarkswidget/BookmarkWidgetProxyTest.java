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
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.PendingIntent;
import android.appwidget.AppWidgetManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Looper;
import android.view.WindowManager;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;

import com.google.android.apps.chrome.appwidget.bookmarks.BookmarkThumbnailWidgetProvider;

import org.chromium.base.IntentUtils;
import org.chromium.base.library_loader.ProcessInitException;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.FakeBookmarkModel;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.init.BrowserParts;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.webapps.ShortcutSource;
import org.chromium.url.GURL;

import java.util.concurrent.TimeUnit;

@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkWidgetProxyTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private BookmarkModel mMockBookmarkModel;
    @Mock private ChromeBrowserInitializer mChromeBrowserInitializer;
    @Captor private ArgumentCaptor<Runnable> mRunnableCaptor;
    @Captor private ArgumentCaptor<BrowserParts> mBrowserPartsCaptor;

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
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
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
                nextIntent.getStringExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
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
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpBookmarkId.toString());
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
                nextIntent.getStringExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertTrue(
                "HTTP URL should have trusted extras attached.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_EmptyUrl_LaunchesChromeMain() {
        Intent intent = new Intent();
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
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
                nextIntent.getStringExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_AboutBlank_Trusted() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("about:blank"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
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
                nextIntent.getStringExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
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
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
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
                nextIntent.getStringExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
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
            intent.putExtra(
                    BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, bookmarkId.toString());

            BookmarkWidgetProxy activity =
                    Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

            Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(nextIntent);
            assertEquals(Uri.parse(url), nextIntent.getData());
            assertEquals(
                    bookmarkId.toString(),
                    nextIntent.getStringExtra(
                            BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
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
            intent.putExtra(
                    BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, shiftedId.toString());

            BookmarkWidgetProxy activity =
                    Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

            Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(nextIntent);
            assertEquals(Uri.parse("https://reading.test/second"), nextIntent.getData());
            assertNull(
                    nextIntent.getStringExtra(
                            BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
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
    public void testOnCreate_ColdStart_AsyncModelLoad_KeepsAliveAndLaunchesOnLoaded() {
        setUpAsyncMockBookmarkModel();

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();

        assertFalse(
                "Activity should stay alive while waiting for BookmarkModel to load.",
                activity.isFinishing());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
        WindowManager.LayoutParams params = activity.getWindow().getAttributes();
        assertTrue((params.flags & WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE) != 0);
        assertTrue((params.flags & WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE) != 0);
        assertEquals(0f, params.alpha, 0f);

        verify(mMockBookmarkModel).finishLoadingBookmarkModel(mRunnableCaptor.capture());
        mRunnableCaptor.getValue().run();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertEquals(Uri.parse("https://www.google.com/"), nextIntent.getData());
        assertTrue(IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());

        // Timeout must be canceled after a verified launch.
        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnCreate_ColdStart_ModelLoadTimeout_LaunchesUntrustedView() {
        setUpAsyncMockBookmarkModel();

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        verify(mMockBookmarkModel).finishLoadingBookmarkModel(mRunnableCaptor.capture());

        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        assertTrue("Activity should finish after model load timeout.", activity.isFinishing());
        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "https://www.google.com/");

        // A late callback firing after timeout must be a no-op.
        mRunnableCaptor.getValue().run();
        verify(mMockBookmarkModel, never()).getBookmarkById(any());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnCreate_ColdStart_DestroyedBeforeModelLoad_CancelsLaunch() {
        setUpAsyncMockBookmarkModel();

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        verify(mMockBookmarkModel).finishLoadingBookmarkModel(mRunnableCaptor.capture());

        controller.destroy();
        mRunnableCaptor.getValue().run();
        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);

        verify(mMockBookmarkModel, never()).getBookmarkById(any());
        assertNull(
                "Late callback after onDestroy() must not start ChromeLauncherActivity.",
                Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnCreate_ColdStart_StoppedBeforeModelLoad_CancelsLaunchAndFinishes() {
        setUpAsyncMockBookmarkModel();

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        verify(mMockBookmarkModel).finishLoadingBookmarkModel(mRunnableCaptor.capture());

        controller.pause().stop();
        assertTrue(
                "Activity should finish when stopped during async load.", activity.isFinishing());

        mRunnableCaptor.getValue().run();
        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);

        verify(mMockBookmarkModel, never()).getBookmarkById(any());
        assertNull(
                "Late callback after onStop() must not start ChromeLauncherActivity.",
                Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnNewIntent_CancelsPendingLaunchAndHandlesNewIntent() {
        setUpAsyncMockBookmarkModel();

        Intent firstIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        firstIntent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, firstIntent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        verify(mMockBookmarkModel).finishLoadingBookmarkModel(mRunnableCaptor.capture());

        Intent secondIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("chrome-native://bookmarks/"));
        controller.newIntent(secondIntent);

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(Uri.parse("chrome-native://bookmarks/"), nextIntent.getData());
        assertTrue(IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());

        // The canceled callback and timeout from the first intent must be no-ops.
        mRunnableCaptor.getValue().run();
        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        verify(mMockBookmarkModel, never()).getBookmarkById(any());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnNewIntent_AsyncToAsync_CancelsFirstAndArmsFullTimeoutForSecond() {
        setUpAsyncMockBookmarkModel();
        when(mMockBookmarkModel.getBookmarkById(mHttpBookmarkId))
                .thenReturn(mBookmarkModel.getBookmarkById(mHttpBookmarkId));

        Intent firstIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        firstIntent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, firstIntent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        long firstElapsedMs = 3000L;
        Shadows.shadowOf(Looper.getMainLooper()).idleFor(firstElapsedMs, TimeUnit.MILLISECONDS);
        assertFalse(activity.isFinishing());

        Intent secondIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("http://example.com/path"));
        secondIntent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpBookmarkId.toString());
        controller.newIntent(secondIntent);
        assertFalse(activity.isFinishing());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());

        verify(mMockBookmarkModel, times(2)).finishLoadingBookmarkModel(mRunnableCaptor.capture());
        Runnable firstCallback = mRunnableCaptor.getAllValues().get(0);
        Runnable secondCallback = mRunnableCaptor.getAllValues().get(1);

        // The first late callback must be canceled.
        firstCallback.run();
        verify(mMockBookmarkModel, never()).getBookmarkById(any());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
        assertFalse(activity.isFinishing());

        // Advancing to the first timeout deadline must not fire.
        long remainingFirstTimeoutMs =
                BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS - firstElapsedMs;
        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(remainingFirstTimeoutMs, TimeUnit.MILLISECONDS);
        assertFalse("First timeout must be canceled after onNewIntent().", activity.isFinishing());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());

        // Advancing through the rest of the second intent's full timeout fires the fallback for
        // the second URL.
        Shadows.shadowOf(Looper.getMainLooper()).idleFor(firstElapsedMs, TimeUnit.MILLISECONDS);
        assertTrue(
                "Activity should finish when second intent's timeout expires.",
                activity.isFinishing());
        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "http://example.com/path");

        // A late second callback firing after the second timeout must be a no-op.
        secondCallback.run();
        verify(mMockBookmarkModel, never()).getBookmarkById(any());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnNewIntent_DuplicateTap_KeepsPendingLaunch() {
        setUpAsyncMockBookmarkModel();

        Intent firstIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        firstIntent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, firstIntent).setup();
        BookmarkWidgetProxy activity = controller.get();

        long firstElapsedMs = 3000L;
        Shadows.shadowOf(Looper.getMainLooper()).idleFor(firstElapsedMs, TimeUnit.MILLISECONDS);

        Intent duplicateIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        duplicateIntent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());
        controller.newIntent(duplicateIntent);
        assertFalse(activity.isFinishing());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());

        // The duplicate tap must not restart the model load or cancel the first callback.
        verify(mMockBookmarkModel).finishLoadingBookmarkModel(mRunnableCaptor.capture());
        mRunnableCaptor.getValue().run();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(Uri.parse("https://www.google.com/"), nextIntent.getData());
        assertTrue(IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());

        // The original timeout is canceled by the launch, so nothing else fires.
        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        assertNull(
                "Only one launch is expected for duplicate taps.",
                Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnCreate_ColdStart_AsyncStartupSucceeds_LaunchesBookmark() {
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();

        assertFalse(
                "Activity should stay alive while waiting for async native startup.",
                activity.isFinishing());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
        WindowManager.LayoutParams params = activity.getWindow().getAttributes();
        assertTrue((params.flags & WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE) != 0);
        assertTrue((params.flags & WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE) != 0);
        assertEquals(0f, params.alpha, 0f);

        BrowserParts parts = captureAsyncStartupParts();
        assertTrue(parts.shouldStartGpuProcess());

        ProfileManager.setLastUsedProfileForTesting(mProfile);
        parts.finishNativeInitialization();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(Uri.parse("https://www.google.com/"), nextIntent.getData());
        assertTrue(IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());

        // Timeout must be canceled after a verified launch.
        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void
            testOnCreate_ColdStart_ProfileInitializedBeforeFullBrowserInit_WaitsForAsyncStartup() {
        when(mChromeBrowserInitializer.isFullBrowserInitialized()).thenReturn(false);
        FirstRunStatus.setFirstRunFlowComplete(true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();

        assertFalse(
                "Activity should wait for full browser init even after ProfileManager initializes.",
                activity.isFinishing());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());

        BrowserParts parts = captureAsyncStartupParts();

        parts.finishNativeInitialization();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(Uri.parse("https://www.google.com/"), nextIntent.getData());
        assertTrue(IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());

        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnCreate_ColdStart_AsyncStartupAndModelLoadShareTimeout() {
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(true);
        setUpAsyncMockBookmarkModel();

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        BrowserParts parts = captureAsyncStartupParts();

        long startupElapsedMs = 3000L;
        Shadows.shadowOf(Looper.getMainLooper()).idleFor(startupElapsedMs, TimeUnit.MILLISECONDS);
        assertFalse(activity.isFinishing());

        ProfileManager.setLastUsedProfileForTesting(mProfile);
        parts.finishNativeInitialization();
        assertFalse(activity.isFinishing());

        verify(mMockBookmarkModel).finishLoadingBookmarkModel(mRunnableCaptor.capture());

        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(
                        BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS - startupElapsedMs,
                        TimeUnit.MILLISECONDS);
        assertTrue(
                "Activity should finish when shared startup + model load timeout expires.",
                activity.isFinishing());
        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "https://www.google.com/");

        // A late model-loaded callback must be a no-op.
        mRunnableCaptor.getValue().run();
        verify(mMockBookmarkModel, never()).getBookmarkById(any());
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnCreate_ColdStart_AsyncStartupFailure_LaunchesUntrustedView() {
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        BrowserParts parts = captureAsyncStartupParts();

        parts.onStartupFailure(/* failureCause= */ null);

        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "https://www.google.com/");
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ColdStart_AsyncStartupTimeout_LaunchesUntrustedView() {
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        verify(mChromeBrowserInitializer)
                .handlePreNativeStartupAndLoadLibraries(mBrowserPartsCaptor.capture());
        BrowserParts parts = mBrowserPartsCaptor.getValue();

        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        assertTrue("Activity should finish after async startup timeout.", activity.isFinishing());
        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "https://www.google.com/");

        // A late native-init callback firing after timeout must be a no-op.
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        parts.finishNativeInitialization();
        assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void testOnCreate_ColdStart_DestroyedBeforeAsyncStartup_CancelsLaunch() {
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();
        assertFalse(activity.isFinishing());

        verify(mChromeBrowserInitializer)
                .handlePreNativeStartupAndLoadLibraries(mBrowserPartsCaptor.capture());
        BrowserParts parts = mBrowserPartsCaptor.getValue();

        controller.destroy();
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        parts.finishNativeInitialization();
        Shadows.shadowOf(Looper.getMainLooper())
                .idleFor(BookmarkWidgetProxy.LAUNCH_VALIDATION_TIMEOUT_MS, TimeUnit.MILLISECONDS);

        assertNull(
                "Late startup callback after onDestroy() must not start ChromeLauncherActivity.",
                Shadows.shadowOf(activity).getNextStartedActivity());
    }

    @Test
    public void
            testOnCreate_ColdStart_ProfileStillUninitializedAfterStartup_LaunchesUntrustedView() {
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(true);

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        ActivityController<BookmarkWidgetProxy> controller =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup();
        BookmarkWidgetProxy activity = controller.get();

        BrowserParts parts = captureAsyncStartupParts();

        parts.finishNativeInitialization();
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
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertEquals(Intent.ACTION_MAIN, nextIntent.getAction());
        assertTrue(nextIntent.hasCategory(Intent.CATEGORY_LAUNCHER));
        assertNull(nextIntent.getData());
        assertNull(nextIntent.getStringExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        assertFalse(
                "Pre-FRE fallback launch should not attach trusted intent extras.",
                IntentUtils.isTrustedIntentFromSelf(nextIntent));
        assertTrue(activity.isFinishing());
    }

    @Test
    public void testOnCreate_ColdStart_ProcessInitException_LaunchesUntrustedView() {
        ProfileManager.resetForTesting();
        FirstRunStatus.setFirstRunFlowComplete(true);
        doThrow(new ProcessInitException(/* errorCode= */ 0))
                .when(mChromeBrowserInitializer)
                .handlePreNativeStartupAndLoadLibraries(any());

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/"));
        intent.putExtra(
                BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, mHttpsBookmarkId.toString());

        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        verify(mChromeBrowserInitializer).handlePreNativeStartupAndLoadLibraries(any());
        assertUntrustedViewLaunch(
                Shadows.shadowOf(activity).getNextStartedActivity(), "https://www.google.com/");
        assertTrue(activity.isFinishing());
    }

    private void setUpAsyncMockBookmarkModel() {
        when(mMockBookmarkModel.finishLoadingBookmarkModel(any())).thenReturn(false);
        when(mMockBookmarkModel.getBookmarkById(mHttpsBookmarkId))
                .thenReturn(mBookmarkModel.getBookmarkById(mHttpsBookmarkId));
        BookmarkModel.setInstanceForTesting(mMockBookmarkModel);
    }

    private BrowserParts captureAsyncStartupParts() {
        verify(mChromeBrowserInitializer)
                .handlePreNativeStartupAndLoadLibraries(mBrowserPartsCaptor.capture());
        BrowserParts parts = mBrowserPartsCaptor.getValue();
        verify(mChromeBrowserInitializer)
                .handlePostNativeStartup(/* isAsync= */ eq(true), eq(parts));
        return parts;
    }

    private static void assertUntrustedViewLaunch(@Nullable Intent nextIntent, String expectedUrl) {
        assertNotNull(nextIntent);
        assertEquals(
                ChromeLauncherActivity.class.getName(), nextIntent.getComponent().getClassName());
        assertEquals(Intent.ACTION_VIEW, nextIntent.getAction());
        assertEquals(Uri.parse(expectedUrl), nextIntent.getData());
        assertTrue(nextIntent.hasCategory(Intent.CATEGORY_BROWSABLE));
        assertNull(nextIntent.getStringExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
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
            intent.putExtra(BrowserIntentUtils.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, bookmarkId);
        }
        BookmarkWidgetProxy activity =
                Robolectric.buildActivity(BookmarkWidgetProxy.class, intent).setup().get();

        Intent nextIntent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNull(message, nextIntent);
        assertTrue(activity.isFinishing());
    }
}
