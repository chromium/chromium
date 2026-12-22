// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.searchwidget;

import android.app.Activity;
import android.app.SearchManager;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxLoadUrlParams;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabwindow.TabWindowInfo;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;
import org.chromium.chrome.browser.tabwindow.WindowId;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.IntentOrigin;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.ResolutionType;
import org.chromium.chrome.browser.ui.searchactivityutils.SearchActivityExtras.SearchType;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.url.GURL;

/** Class facilitating interactions with the SearchActivity and the Omnibox. */
@NullMarked
public class SearchActivityUtils {
    private static final String TAG = "SAUtils";

    /** Delegate for {@link #resolveOmniboxRequestForResult(Activity, OmniboxLoadUrlParams)}. */
    public interface TestDelegate {
        void resolveOmniboxRequestForResult(
                Activity activity, @Nullable OmniboxLoadUrlParams params);
    }

    private static @Nullable TestDelegate sDelegate;

    /**
     * Retrieve the intent origin.
     *
     * @param intent intent received by SearchActivity
     * @return the origin of an intent
     */
    /* package */ static @IntentOrigin int getIntentOrigin(Intent intent) {
        if (Intent.ACTION_WEB_SEARCH.equals(intent.getAction())) {
            return IntentOrigin.WEB_SEARCH;
        }

        if (IntentUtils.isTrustedIntentFromSelf(intent)) {
            return IntentUtils.safeGetIntExtra(
                    intent, SearchActivityExtras.EXTRA_ORIGIN, IntentOrigin.UNKNOWN);
        }

        return IntentOrigin.UNKNOWN;
    }

    /**
     * Returns the document url associated with the intent, if the intent is trusted and carries
     * valid URL.
     */
    /* package */ static @Nullable GURL getIntentUrl(Intent intent) {
        if (IntentUtils.isTrustedIntentFromSelf(intent)) {
            var gurl =
                    new GURL(
                            IntentUtils.safeGetStringExtra(
                                    intent, SearchActivityExtras.EXTRA_CURRENT_URL));
            if (!GURL.isEmptyOrInvalid(gurl)) return gurl;
        }
        return null;
    }

    /** Returns the package name on behalf of which the intent was issued. */
    /* package */ static @Nullable String getReferrer(Intent intent) {
        String referrer = null;
        if (IntentUtils.isTrustedIntentFromSelf(intent)) {
            referrer = IntentUtils.safeGetStringExtra(intent, SearchActivityExtras.EXTRA_REFERRER);
            if (referrer != null
                    && !referrer.matches(SearchActivityExtras.REFERRER_VALIDATION_REGEX)) {
                Log.e(
                        TAG,
                        String.format(
                                "Invalid referrer: '%s' found. Referrer will be removed.",
                                referrer));
                referrer = null;
            }
        }
        return TextUtils.isEmpty(referrer) ? null : referrer;
    }

    /** Returns whether intent requests a response (true) or action (false). */
    /* package */ static @ResolutionType int getResolutionType(Intent intent) {
        return IntentUtils.isTrustedIntentFromSelf(intent)
                ? IntentUtils.safeGetIntExtra(
                        intent,
                        SearchActivityExtras.EXTRA_RESOLUTION_TYPE,
                        ResolutionType.OPEN_IN_CHROME)
                : ResolutionType.OPEN_IN_CHROME;
    }

    /** Returns the incognito status of the associated launching activity. */
    /* package */ static boolean getIntentIncognitoStatus(Intent intent) {
        return IntentUtils.isTrustedIntentFromSelf(intent)
                && IntentUtils.safeGetBooleanExtra(
                        intent, SearchActivityExtras.EXTRA_IS_INCOGNITO, false);
    }

    /** Returns the ID of the Chrome window that launched the activity, if any. */
    /* package */ static @WindowId int getIntentOriginWindow(Intent intent) {
        if (IntentUtils.isTrustedIntentFromSelf(intent)) {
            return IntentUtils.safeGetIntExtra(
                    intent,
                    SearchActivityExtras.EXTRA_ORIGINATING_WINDOW_ID,
                    TabWindowManager.INVALID_WINDOW_ID);
        }

        return TabWindowManager.INVALID_WINDOW_ID;
    }

    /** Returns the caller-supplied initial search query. */
    /* package */ static @Nullable String getIntentQuery(Intent intent) {
        if (getIntentOrigin(intent) == IntentOrigin.WEB_SEARCH) {
            return IntentUtils.safeGetStringExtra(intent, SearchManager.QUERY);
        }

        // Unlike most other intents, this does not require trusted extras.
        return IntentUtils.safeGetStringExtra(intent, SearchManager.QUERY);
    }

    /**
     * Retrieve the intent search type.
     *
     * @param intent intent received by SearchActivity
     * @return the requested search type
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public static @SearchType int getIntentSearchType(Intent intent) {
        if (IntentUtils.isTrustedIntentFromSelf(intent)) {
            return IntentUtils.safeGetIntExtra(
                    intent, SearchActivityExtras.EXTRA_SEARCH_TYPE, SearchType.TEXT);
        }

        return SearchType.TEXT;
    }

    /**
     * Returns the request type the Omnibox should begin in. Honored only when the intent is trusted
     * and One Step AIM Access is enabled; otherwise SEARCH.
     */
    /* package */ static @AutocompleteRequestType int getIntentRequestType(Intent intent) {
        if (ChromeFeatureList.sOneStepAimAccess.isEnabled()
                && IntentUtils.isTrustedIntentFromSelf(intent)) {
            return IntentUtils.safeGetIntExtra(
                    intent,
                    SearchActivityExtras.EXTRA_REQUEST_TYPE,
                    AutocompleteRequestType.SEARCH);
        }

        return AutocompleteRequestType.SEARCH;
    }

    /** Builds the {@link SearchActivitySession} describing the search requested by the intent. */
    /* package */ static SearchActivitySession getIntentSession(Intent intent) {
        return new SearchActivitySession(
                getIntentOrigin(intent),
                getIntentSearchType(intent),
                getIntentRequestType(intent),
                getIntentQuery(intent),
                getIntentUrl(intent));
    }

    /**
     * Resolve the {@link requestOmniboxForResult}.
     *
     * @param activity the activity resolving the request
     * @param params optional URL dictating how to resolve the request: null/invalid/empty value
     *     results with canceled request; anything else resolves request successfully
     */
    /* package */ static void resolveOmniboxRequestForResult(
            Activity activity, @Nullable OmniboxLoadUrlParams params) {
        if (sDelegate != null) {
            sDelegate.resolveOmniboxRequestForResult(activity, params);
            return;
        }
        var intent = createLoadUrlIntent(activity.getCallingActivity(), params);
        if (intent != null) {
            activity.setResult(Activity.RESULT_OK, intent);
        } else {
            activity.setResult(Activity.RESULT_CANCELED);
        }
    }

    public static void setDelegateForTesting(TestDelegate delegate) {
        sDelegate = delegate;
        ResettersForTesting.register(() -> sDelegate = null);
    }

    /**
     * Creates an intent that can be used to launch Chrome.
     *
     * @param params information about what url to load and what additional data to pass
     * @return the intent will be passed to ChromeLauncherActivity.
     */
    /* package */ static Intent createIntentForStartActivity(
            @Nullable OmniboxLoadUrlParams params) {
        var intent =
                createLoadUrlIntent(
                        new ComponentName(
                                ContextUtils.getApplicationContext(), ChromeLauncherActivity.class),
                        params);
        assert intent != null;

        intent.setAction(Intent.ACTION_VIEW);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NEW_DOCUMENT);
        return intent;
    }

    /**
     * Create a base intent that can be used to open Chrome and (optionally) load specific URL.
     *
     * @param context the current context
     * @param recipient the activity being targeted
     * @param params the OmniboxLoadUrlParams describing what URL to load and what extra data to
     *     pass
     * @return Intent, if all the supplied data is valid, otherwise null
     */
    @VisibleForTesting
    /* package */ static @Nullable Intent createLoadUrlIntent(
            @Nullable ComponentName recipient, @Nullable OmniboxLoadUrlParams params) {
        var intent =
                new Intent()
                        .putExtra(SearchActivity.EXTRA_FROM_SEARCH_ACTIVITY, true)
                        .setComponent(recipient);

        // Do not pass any of these information if the calling package is something we did not
        // expect, but somehow it managed to fabricate a trust token.
        if (!IntentUtils.intentTargetsSelf(intent)) {
            return null;
        }

        IntentUtils.addTrustedIntentExtras(intent);

        // Optionally attach target page URL - only if params are available and valid.
        if (params == null || TextUtils.isEmpty(params.url)) return intent;

        GURL fixedUrl = UrlFormatter.fixupUrl(params.url);
        if (GURL.isEmptyOrInvalid(fixedUrl)) return intent;

        // Attach information about page to load.
        intent.setData(Uri.parse(fixedUrl.getSpec()));
        String postDataType = params.extraHeaders.get("Content-Type");
        if (!TextUtils.isEmpty(postDataType)
                && params.postData != null
                && params.postData.length != 0) {
            intent.putExtra(IntentHandler.EXTRA_POST_DATA_TYPE, postDataType)
                    .putExtra(IntentHandler.EXTRA_POST_DATA, params.postData);
        }
        if (params.navigationInitiator != null) {
            intent.putExtra(
                    IntentHandler.EXTRA_NAVIGATION_INITIATOR,
                    params.navigationInitiator.intValue());
        }

        return intent;
    }

    /**
     * Brings the specified tab to the front with the given selection type. If the tab is in the
     * current model of the current activity, it switches to the tab directly. Otherwise, it
     * launches an intent to activate the tab in its respective window/activity. Does nothing if
     * {@code tabWindowInfo.tabModel} does not match {@code tabModelSelector}'s active profile/OTR
     * state.
     *
     * @param activity The current activity.
     * @param tabModelSelector The TabModelSelector for the current activity.
     * @param tabWindowInfo Information about the tab and its window.
     * @param url The URL of the tab.
     * @param selectionType The {@link TabSelectionType} to use when selecting the tab in the
     *     current model.
     * @param onTabSwitched A callback to run after switching to the tab or launching the intent.
     * @return Whether the tab was switched to or its activation intent was launched.
     */
    public static boolean bringTabToFront(
            Activity activity,
            @Nullable TabModelSelector tabModelSelector,
            TabWindowInfo tabWindowInfo,
            GURL url,
            @TabSelectionType int selectionType,
            @Nullable Runnable onTabSwitched) {
        if (tabModelSelector == null) return false;
        TabModel tabModel = tabWindowInfo.tabModel;
        // Refuse to switch across profile or OTR boundaries.
        if (!hasMatchingProfile(tabModelSelector, tabModel)) return false;
        int tabId = tabWindowInfo.tab.getId();

        if (tabModelSelector.getCurrentModel() == tabModel) {
            int tabIndex = tabModel.indexOf(tabWindowInfo.tab);
            if (tabIndex == TabModel.INVALID_TAB_INDEX) return false;
            tabModel.setIndex(tabIndex, selectionType);
            if (onTabSwitched != null) {
                onTabSwitched.run();
            }
            return true;
        }

        Intent intent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        tabId, IntentHandler.BringToFrontSource.ACTIVATE_TAB);
        intent.setData(Uri.parse(url.getSpec()));
        IntentHandler.setTabLaunchType(intent, TabLaunchType.FROM_OMNIBOX);
        MultiWindowUtils.launchIntentInMaybeClosedWindow(activity, intent, tabWindowInfo.windowId);
        if (onTabSwitched != null) {
            onTabSwitched.run();
        }
        return true;
    }

    /**
     * Returns whether {@code targetModel} belongs to the same {@link Profile} (including OTR state)
     * as {@code tabModelSelector}'s active model.
     */
    private static boolean hasMatchingProfile(
            TabModelSelector tabModelSelector, TabModel targetModel) {
        TabModel currentModel = tabModelSelector.getCurrentModel();
        Profile targetProfile = targetModel.getProfile();
        // Reject missing models and unmaterialized (null-profile) targets.
        if (currentModel == null || targetProfile == null) return false;

        Profile currentProfile = getCurrentProfile(tabModelSelector, currentModel);
        // Compare Profile instances directly (different profiles share the primary OtrProfileId,
        // and regular vs. OTR profiles are distinct instances).
        return currentProfile != null && currentProfile.equals(targetProfile);
    }

    /**
     * Resolves the {@link Profile} for {@code currentModel}, falling back to the selector's OTR
     * profile when {@code currentModel} is an empty 0-tab Incognito model.
     */
    private static @Nullable Profile getCurrentProfile(
            TabModelSelector tabModelSelector, TabModel currentModel) {
        Profile profile = currentModel.getProfile();
        if (profile != null || !currentModel.isOffTheRecord()) return profile;

        // A 0-tab IncognitoTabModelImpl returns null from getProfile(). Query the activity's own
        // OTR profile (which may be non-primary) without creating one so switches to another
        // window's matching Incognito tab still succeed.
        Profile regularProfile = tabModelSelector.getProfile(/* offTheRecord= */ false);
        if (regularProfile == null || regularProfile.shutdownStarted()) return null;
        return tabModelSelector.getProfile(/* offTheRecord= */ true);
    }
}
