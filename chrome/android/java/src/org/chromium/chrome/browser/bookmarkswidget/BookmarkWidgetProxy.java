// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarkswidget;

import static org.chromium.build.NullUtil.assertNonNull;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;

import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.firstrun.FirstRunFlowSequencer;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.webapps.ShortcutSource;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.url.GURL;

import java.util.Locale;
import java.util.Set;

/** Proxy that responds to tapping on the Bookmarks widget. */
@NullMarked
public class BookmarkWidgetProxy extends Activity {
    private static final String TAG = "BookmarkWidgetProxy";

    // Widget taps are stamped with trusted intent extras, so IntentHandler skips the checks it
    // applies to untrusted senders and any host reachable from here runs with Chrome's own
    // authority. The allowlist is therefore limited to hosts that never treat a path or query
    // parameter as a nested URL to navigate to; they may still carry a payload (a bookmarks
    // folder path, a history search term), but none of it becomes a navigation. The "pdf" host
    // is excluded because its "link?url=" parameter does exactly that, and would smuggle
    // file://, content:// and cookie-bearing http(s) loads past those checks.
    private static final Set<String> ALLOWED_CHROME_NATIVE_HOSTS =
            Set.of(
                    UrlConstants.BOOKMARKS_HOST,
                    UrlConstants.RECENT_TABS_HOST,
                    UrlConstants.DOWNLOADS_HOST,
                    UrlConstants.HISTORY_HOST,
                    UrlConstants.NTP_HOST);

    @Override
    public void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        handleIntent(getIntent());
    }

    private void handleIntent(Intent intent) {
        if (BookmarkWidgetServiceImpl.getChangeFolderAction().equals(intent.getAction())) {
            BookmarkWidgetServiceImpl.changeFolder(intent);
            finish();
            return;
        }

        Uri data = intent.getData();
        if (!isSafeBookmarkUrl(data)) {
            Log.w(TAG, "Ignoring untrusted or unsafe bookmark widget URL: " + data);
            finish();
            return;
        }

        if (isHttpOrHttpsUri(data)) {
            assertNonNull(data);
            handleHttpBookmarkLaunch(intent, data);
            return;
        }

        // Non-http(s) paths stay synchronous and pure Java, and never propagate
        // EXTRA_PAGE_TRANSITION_BOOKMARK_ID.
        Intent view = buildLaunchIntent(data, /* bookmarkId= */ null);
        startActivity(this, view);
        finish();
    }

    private void handleHttpBookmarkLaunch(Intent intent, Uri data) {
        BookmarkId bookmarkId =
                BookmarkWidgetServiceImpl.parseBookmarkId(
                        IntentUtils.safeGetStringExtra(
                                intent, IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID));
        if (bookmarkId == null) {
            Log.w(TAG, "Ignoring bookmark widget URL with missing or invalid bookmark ID.");
            finish();
            return;
        }

        ChromeBrowserInitializer initializer = ChromeBrowserInitializer.getInstance();
        if (!initializer.isFullBrowserInitialized() || !ProfileManager.isInitialized()) {
            if (FirstRunFlowSequencer.checkIfFirstRunIsNecessary(
                    /* preferLightweightFre= */ false, /* isCct= */ false)) {
                Log.w(
                        TAG,
                        "Launching untrusted main intent before First Run Experience completes.");
                startActivity(this, createLauncherIntent(/* data= */ null));
                finish();
                return;
            }
            Log.w(
                    TAG,
                    "Browser or ProfileManager not initialized; launching bookmark widget URL"
                            + " untrusted.");
            launchUntrustedViewAndFinish(data);
            return;
        }

        GURL targetUrl = new GURL(data.toString());
        if (GURL.isEmptyOrInvalid(targetUrl)) {
            Log.w(TAG, "Ignoring invalid bookmark widget URL.");
            finish();
            return;
        }

        BookmarkModel bookmarkModel =
                BookmarkModel.getForProfile(ProfileManager.getLastUsedRegularProfile());
        if (!bookmarkModel.isBookmarkModelLoaded()) {
            Log.w(TAG, "BookmarkModel not loaded; launching bookmark widget URL untrusted.");
            launchUntrustedViewAndFinish(data);
            return;
        }

        validateAndLaunchBookmark(bookmarkModel, bookmarkId, targetUrl);
    }

    private void validateAndLaunchBookmark(
            BookmarkModel bookmarkModel, BookmarkId bookmarkId, GURL targetUrl) {
        BookmarkItem item = bookmarkModel.getBookmarkById(bookmarkId);
        if (item != null && !item.isFolder() && targetUrl.equals(item.getUrl())) {
            Intent view =
                    buildLaunchIntent(Uri.parse(item.getUrl().getSpec()), bookmarkId.toString());
            startActivity(this, view);
        } else if (bookmarkId.getType() == BookmarkType.READING_LIST
                && bookmarkModel.isBookmarked(targetUrl)) {
            // Reading List IDs are assigned from an in-memory counter that resets on restart, so
            // cached widget rows can hold a stale r<N> ID. IntentHandler ignores non-NORMAL IDs,
            // so validate by URL and omit EXTRA_PAGE_TRANSITION_BOOKMARK_ID.
            Intent view = buildLaunchIntent(Uri.parse(targetUrl.getSpec()), /* bookmarkId= */ null);
            startActivity(this, view);
        } else {
            // Unlike cold-start or unloaded-model fallback (which launches an untrusted view
            // because validation could not complete), a definitive model mismatch intentionally
            // fails closed.
            Log.w(TAG, "Ignoring unverified bookmark widget URL.");
        }
        finish();
    }

    private void launchUntrustedViewAndFinish(Uri data) {
        startActivity(this, createLauncherIntent(data));
        finish();
    }

    private Intent buildLaunchIntent(@Nullable Uri data, @Nullable String bookmarkId) {
        Intent view = createLauncherIntent(data);

        view.putExtra(WebappConstants.EXTRA_SOURCE, ShortcutSource.BOOKMARK_NAVIGATOR_WIDGET);
        view.putExtra(WebappConstants.REUSE_URL_MATCHING_TAB_ELSE_NEW_TAB, true);

        if (bookmarkId != null) {
            view.putExtra(IntentHandler.EXTRA_PAGE_TRANSITION_BOOKMARK_ID, bookmarkId);
        }

        IntentUtils.addTrustedIntentExtras(view);
        return view;
    }

    private Intent createLauncherIntent(@Nullable Uri data) {
        // The outbound intent is built from scratch rather than by reusing or forwarding the
        // incoming Intent. Attacker-supplied extras include URL sources that IntentHandler
        // consults at a higher priority than the data URI, bypassing caller validation. Only the
        // validated data URI (and, in buildLaunchIntent(), bookmarkId) crosses this boundary.
        if (data == null || Uri.EMPTY.equals(data)) {
            Intent main = new Intent(this, ChromeLauncherActivity.class);
            main.setAction(Intent.ACTION_MAIN);
            main.addCategory(Intent.CATEGORY_LAUNCHER);
            return main;
        }
        Intent view = new Intent(Intent.ACTION_VIEW, data);
        view.setClass(this, ChromeLauncherActivity.class);
        view.addCategory(Intent.CATEGORY_BROWSABLE);
        return view;
    }

    private static boolean isHttpOrHttpsUri(@Nullable Uri data) {
        if (data == null || Uri.EMPTY.equals(data)) {
            return false;
        }
        String scheme = data.getScheme();
        if (scheme == null) {
            return false;
        }
        String lowerScheme = scheme.toLowerCase(Locale.US);
        return UrlConstants.HTTP_SCHEME.equals(lowerScheme)
                || UrlConstants.HTTPS_SCHEME.equals(lowerScheme);
    }

    private static boolean isSafeBookmarkUrl(@Nullable Uri data) {
        if (data == null || Uri.EMPTY.equals(data)) {
            return true;
        }
        if (isHttpOrHttpsUri(data)) {
            String host = data.getHost();
            return host != null && !host.isEmpty();
        }
        String scheme = data.getScheme();
        if (scheme == null) {
            return false;
        }
        String lowerScheme = scheme.toLowerCase(Locale.US);

        if (UrlConstants.CHROME_NATIVE_SCHEME.equals(lowerScheme)) {
            return isSafeChromeNativeUri(data);
        }

        if (UrlConstants.ABOUT_SCHEME.equals(lowerScheme)) {
            String uriString = data.toString();
            return ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL.equals(uriString)
                    || ContentUrlConstants.ABOUT_BLANK_URL.equals(uriString);
        }
        return false;
    }

    private static boolean isSafeChromeNativeUri(Uri data) {
        // Uri percent-decodes getHost() but not getEncodedAuthority(), so requiring them to be
        // equal forces the authority to be a bare literal host: no credentials, no port, no
        // escapes, nothing else that could make Uri and GURL disagree on the effective host.
        String host = data.getHost();
        if (host == null || !host.equals(data.getEncodedAuthority())) {
            return false;
        }
        // Locale.US, not the default locale: under tr-TR "HISTORY".toLowerCase() yields a dotless
        // i and would miss the allowlist.
        return ALLOWED_CHROME_NATIVE_HOSTS.contains(host.toLowerCase(Locale.US));
    }

    void startActivity(Context context, Intent intent) {
        try {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            context.startActivity(intent);
        } catch (Exception e) {
            Log.w(TAG, "Failed to start intent activity", e);
        }
    }

    static PendingIntent createBookmarkProxyLaunchIntent(Context context) {
        Intent intent = new Intent(context, BookmarkWidgetProxy.class);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        return PendingIntent.getActivity(
                context,
                0,
                intent,
                PendingIntent.FLAG_UPDATE_CURRENT
                        | IntentUtils.getPendingIntentMutabilityFlag(true));
    }
}
