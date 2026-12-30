// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser;

import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.AnyThread;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;

import org.chromium.base.UserDataHost;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.framehost.PageImpl;
import org.chromium.content_public.common.Referrer;
import org.chromium.net.NetError;
import org.chromium.network.mojom.ReferrerPolicy;
import org.chromium.ui.base.PageTransition;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.util.HashMap;
import java.util.Map;

/**
 * JNI bridge with content::NavigationHandle
 *
 * <p>All methods must be called on the UI Thread with exception to getMostRecentNavigationState
 */
@JNINamespace("content")
@NullMarked
public class NavigationHandle {
    @JniType("::content::NavigationHandle")
    public interface NativeNavigationHandle extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeNavigationHandle> mNativeNavigationHandle;
    private boolean mIsInPrimaryMainFrame;
    private final boolean mIsRendererInitiated;
    private boolean mIsSameDocument;
    private @PageTransition int mPageTransition;
    private GURL mUrl;
    private @Nullable GURL mReferrerUrl;
    private int mReferrerPolicy;
    private @Nullable GURL mBaseUrlForDataUrl;
    private boolean mHasCommitted;
    private boolean mIsDownload;
    private boolean mIsErrorPage;
    private boolean mIsPrimaryMainFrameFragmentNavigation;
    private boolean mIsValidSearchFormUrl;
    private @NetError int mErrorCode;
    private @Nullable String mErrorDescription;
    private int mHttpStatusCode;
    private @Nullable Origin mInitiatorOrigin;
    private boolean mIsPost;
    private boolean mHasUserGesture;
    private boolean mIsRedirect;
    private boolean mIsExternalProtocol;
    private long mNavigationId;
    private boolean mIsPageActivation;
    private final boolean mIsReload;
    private final boolean mIsHistory;
    private final boolean mIsBack;
    private final boolean mIsForward;
    private final boolean mIsRestore;
    private @Nullable UserDataHost mUserDataHost;
    private boolean mIsPdf;
    private @Nullable String mMimeType;
    private @Nullable WebContents mWebContents;
    private @Nullable Page mCommittedPage;
    private boolean mIsSameOrigin;
    private @Nullable Map<String, String> mResponseHeaders;
    private @Nullable Map<String, String> mRedirectResponseHeaders;
    private int mRedirectHttpStatusCode;
    private int mIgnoredDuplicateNavigationCount;

    private long mNavigationStartMs;
    private boolean mStarted;

    private volatile NavigationState mMostRecentNavigationState;

    public static NavigationHandle createForTesting(
            GURL url,
            boolean isRendererInitiated,
            @PageTransition int transition,
            boolean hasUserGesture) {
        return createForTesting(
                url,
                /* isInPrimaryMainFrame= */ true,
                /* isSameDocument= */ false,
                isRendererInitiated,
                transition,
                hasUserGesture,
                /* isReload= */ false);
    }

    public static NavigationHandle createForTesting(
            GURL url,
            boolean isInPrimaryMainFrame,
            boolean isSameDocument,
            boolean isRendererInitiated,
            @PageTransition int transition,
            boolean hasUserGesture,
            boolean isReload) {
        return createForTesting(
                url,
                isInPrimaryMainFrame,
                isSameDocument,
                isRendererInitiated,
                transition,
                hasUserGesture,
                isReload,
                /* isHistory= */ false,
                /* isBack= */ false,
                /* isForward= */ false,
                /* navigationId= */ 0);
    }

    /** Called by NavigationHandleTestBuilder. Tests should use the builder instead. */
    public static NavigationHandle createForTesting(
            GURL url,
            boolean isInPrimaryMainFrame,
            boolean isSameDocument,
            boolean isRendererInitiated,
            @PageTransition int transition,
            boolean hasUserGesture,
            boolean isReload,
            boolean isHistory,
            boolean isBack,
            boolean isForward,
            long navigationId) {
        assert !(isBack && isForward) : "Navigation cannot be both back and forward";
        assert (!isBack && !isForward) || isHistory
                : "Back/forward navigation must be a history navigation";
        NavigationHandle handle =
                new NavigationHandle(
                        /* nativeNavigationHandle= */ null,
                        url,
                        isRendererInitiated,
                        isReload,
                        isHistory,
                        isBack,
                        isForward,
                        /* isRestore= */ false);
        handle.didStart(
                /* referrerUrl= */ GURL.emptyGURL(),
                /* referrerPolicy= */ ReferrerPolicy.DEFAULT,
                /* baseUrlForDataUrl= */ GURL.emptyGURL(),
                isInPrimaryMainFrame,
                isSameDocument,
                /* initiatorOrigin= */ null,
                transition,
                /* isPost= */ false,
                hasUserGesture,
                /* isRedirect= */ false,
                /* isExternalProtocol= */ false,
                navigationId,
                /* isPageActivation= */ false,
                /* isPdf= */ false,
                /* mimeType= */ "",
                /* navigationStartMs= */ 0,
                /* webContents= */ null);
        return handle;
    }

    @CalledByNative
    NavigationHandle(
            @Nullable JniRawPtr<NativeNavigationHandle> nativeNavigationHandle,
            @JniType("GURL") GURL url,
            boolean isRendererInitiated,
            boolean isReload,
            boolean isHistory,
            boolean isBack,
            boolean isForward,
            boolean isRestore) {
        mNativeNavigationHandle = nativeNavigationHandle;
        mUrl = url;
        mIsRendererInitiated = isRendererInitiated;
        mIsReload = isReload;
        mIsHistory = isHistory;
        mIsBack = isBack;
        mIsForward = isForward;
        mIsRestore = isRestore;
        mResponseHeaders = null;

        takeNavigationStateSnapshot();
    }

    @CalledByNative
    private void didStart(
            @JniType("GURL") GURL referrerUrl,
            int referrerPolicy,
            @JniType("GURL") GURL baseUrlForDataUrl,
            boolean isInPrimaryMainFrame,
            boolean isSameDocument,
            @JniType("std::optional<url::Origin>") @Nullable Origin initiatorOrigin,
            @PageTransition int transition,
            boolean isPost,
            boolean hasUserGesture,
            boolean isRedirect,
            boolean isExternalProtocol,
            long navigationId,
            boolean isPageActivation,
            boolean isPdf,
            @JniType("std::string") String mimeType,
            long navigationStartMs,
            @JniType("content::WebContents*") @Nullable WebContents webContents) {
        mReferrerUrl = referrerUrl;
        mReferrerPolicy = referrerPolicy;
        mBaseUrlForDataUrl = baseUrlForDataUrl;
        mIsInPrimaryMainFrame = isInPrimaryMainFrame;
        mIsSameDocument = isSameDocument;
        mInitiatorOrigin = initiatorOrigin;
        mPageTransition = transition;
        mIsPost = isPost;
        mHasUserGesture = hasUserGesture;
        mIsRedirect = isRedirect;
        mIsExternalProtocol = isExternalProtocol;
        mNavigationId = navigationId;
        mIsPdf = isPdf;
        mIsPageActivation = isPageActivation;
        mMimeType = mimeType;
        mNavigationStartMs = navigationStartMs;
        mWebContents = webContents;

        mStarted = true;

        takeNavigationStateSnapshot();
    }

    /** Returns the navigation start time in milliseconds. */
    public long getNavigationStartMs() {
        assert mStarted;
        return mNavigationStartMs;
    }

    /**
     * The navigation received a redirect. Called once per redirect.
     *
     * @param url The new URL.
     * @param redirectResponseHeaders The headers of the response that caused this redirect.
     * @param redirectHttpStatusCode The HTTP status code of the response that caused this redirect.
     */
    @CalledByNative
    @VisibleForTesting
    public void didRedirect(
            @JniType("GURL") GURL url,
            boolean isExternalProtocol,
            @JniType("GURL") GURL referrerUrl,
            int referrerPolicy,
            @JniType("base::flat_map<std::string, std::string>")
                    Map<String, String> redirectResponseHeaders,
            int redirectHttpStatusCode) {
        mUrl = url;
        mIsRedirect = true;
        mIsExternalProtocol = isExternalProtocol;
        mReferrerUrl = referrerUrl;
        mReferrerPolicy = referrerPolicy;
        mRedirectResponseHeaders = redirectResponseHeaders;
        mRedirectHttpStatusCode = redirectHttpStatusCode;

        takeNavigationStateSnapshot();
    }

    /** The navigation finished. Called once per navigation. */
    @CalledByNative
    @VisibleForTesting
    public void didFinish(
            @JniType("GURL") GURL url,
            boolean isErrorPage,
            boolean hasCommitted,
            boolean isPrimaryMainFrameFragmentNavigation,
            boolean isDownload,
            boolean isValidSearchFormUrl,
            @PageTransition int transition,
            @NetError int errorCode,
            @JniType("std::string") String errorDescription,
            int httpStatuscode,
            boolean isExternalProtocol,
            boolean isPdf,
            @JniType("std::string") String mimeType,
            Page currentPage,
            boolean isSameOrigin,
            @JniType("base::flat_map<std::string, std::string>")
                    Map<String, String> responseHeaders,
            int ignoredDuplicateNavigationCount) {
        mUrl = url;
        mIsErrorPage = isErrorPage;
        mHasCommitted = hasCommitted;
        mIsPrimaryMainFrameFragmentNavigation = isPrimaryMainFrameFragmentNavigation;
        mIsDownload = isDownload;
        mIsValidSearchFormUrl = isValidSearchFormUrl;
        mPageTransition = transition;
        mErrorCode = errorCode;
        mErrorDescription = errorDescription;
        mHttpStatusCode = httpStatuscode;
        mIsExternalProtocol = isExternalProtocol;
        mIsPdf = isPdf;
        mMimeType = mimeType;
        if (mHasCommitted && mIsInPrimaryMainFrame) {
            mCommittedPage = currentPage;
            currentPage.setUrl(url);
        }
        mIsSameOrigin = isSameOrigin;
        mResponseHeaders = responseHeaders;
        mIgnoredDuplicateNavigationCount = ignoredDuplicateNavigationCount;

        takeNavigationStateSnapshot();
    }

    public void callDidRedirectForTesting(GURL url) {
        didRedirect(
                url,
                /* isExternalProtocol= */ false,
                /* referrerUrl= */ GURL.emptyGURL(),
                /* referrerPolicy= */ ReferrerPolicy.DEFAULT,
                /* redirectResponseHeaders= */ new HashMap<>(),
                /* redirectHttpStatusCode= */ 302);
    }

    public void callDidFinishForTesting(GURL url) {
        callDidFinishForTesting(url, true);
    }

    public void callDidFinishForTesting(GURL url, boolean hasCommitted) {
        callDidFinishForTesting(
                url, hasCommitted, /* isSameOrigin= */ true, /* isErrorPage= */ false);
    }

    public void callDidFinishForTesting(
            GURL url, boolean hasCommitted, boolean isSameOrigin, boolean isErrorPage) {
        didFinish(
                url,
                isErrorPage,
                hasCommitted,
                /* isPrimaryMainFrameFragmentNavigation= */ false,
                /* isDownload= */ false,
                /* isValidSearchFormUrl= */ false,
                /* transition= */ mPageTransition,
                /* errorCode= */ isErrorPage ? NetError.ERR_FAILED : NetError.OK,
                /* errorDescription= */ "",
                /* httpStatuscode= */ 200,
                /* isExternalProtocol= */ false,
                /* isPdf= */ false,
                /* mimeType= */ "",
                new PageImpl(
                        /* peerId= */ 0, /* nativePageProxy= */ null, /* isPrerendering= */ false),
                isSameOrigin,
                /* responseHeaders= */ new HashMap<>(),
                /* ignoredDuplicateNavigationCount= */ 0);
    }

    /** Release the C++ pointer. */
    @CalledByNative
    private void release() {
        if (mNativeNavigationHandle != null) {
            mNativeNavigationHandle.release();
            mNativeNavigationHandle = null;
        }
    }

    public @Nullable JniPtr<NativeNavigationHandle> nativeNavigationHandlePtr() {
        return mNativeNavigationHandle;
    }

    /**
     * The URL the frame is navigating to. This may change during the navigation when encountering a
     * server redirect.
     */
    public GURL getUrl() {
        return mUrl;
    }

    /** The referrer URL for the navigation. */
    public GURL getReferrerUrl() {
        assert mStarted;
        return assumeNonNull(mReferrerUrl);
    }

    /** The referrer policy for the navigation. */
    public int getReferrerPolicy() {
        assert mStarted;
        return mReferrerPolicy;
    }

    /** The referrer for the navigation. */
    public @Nullable Referrer getReferrer() {
        assert mStarted;
        GURL referrerUrl = getReferrerUrl();
        if (GURL.isEmptyOrInvalid(referrerUrl)) return null;
        return new Referrer(referrerUrl.getSpec(), getReferrerPolicy());
    }

    /** Used for specifying a base URL for pages loaded via data URLs. */
    public GURL getBaseUrlForDataUrl() {
        assert mStarted;
        return assumeNonNull(mBaseUrlForDataUrl);
    }

    /**
     * Whether the navigation is taking place in the main frame of the primary frame tree. With
     * MPArch (crbug.com/1164280), a WebContents may have additional frame trees for prerendering
     * pages in addition to the primary frame tree (holding the page currently shown to the user).
     * This remains constant over the navigation lifetime.
     */
    public boolean isInPrimaryMainFrame() {
        assert mStarted;
        return mIsInPrimaryMainFrame;
    }

    /**
     * Whether the navigation was initiated by the renderer process. Examples of renderer-initiated
     * navigations include: - <a> link click - changing window.location.href - redirect via the
     * <meta http-equiv="refresh"> tag - using window.history.pushState
     *
     * <p>This method returns false for browser-initiated navigations, including: - any navigation
     * initiated from the omnibox - navigations via suggestions in browser UI - navigations via
     * browser UI: Ctrl-R, refresh/forward/back/home buttons - using window.history.forward() or
     * window.history.back() - any other "explicit" URL navigations, e.g. bookmarks
     */
    public boolean isRendererInitiated() {
        return mIsRendererInitiated;
    }

    /**
     * Whether the previous document in this frame was same-origin with the new one created by this
     * navigation.
     */
    public boolean isSameOrigin() {
        assert mHasCommitted;
        return mIsSameOrigin;
    }

    /**
     * The headers of the response the navigation committed, available once the navigation has
     * finished. The headers of intermediate redirect responses are not included, those are provided
     * by {@link #getRedirectResponseHeaders()}.
     *
     * @return The response headers.
     */
    public @Nullable Map<String, String> getResponseHeaders() {
        return mResponseHeaders;
    }

    /**
     * The headers of the response that caused the most recent redirect, or null if the navigation
     * hasn't been redirected. This is intended to be called from within {@link
     * WebContentsObserver#didRedirectNavigation}, since a subsequent redirect will replace the
     * value.
     *
     * @return The headers of the redirect response.
     */
    public @Nullable Map<String, String> getRedirectResponseHeaders() {
        return mRedirectResponseHeaders;
    }

    /**
     * The HTTP status code of the response that caused the most recent redirect, or 0 if the
     * navigation hasn't been redirected. This is intended to be called from within {@link
     * WebContentsObserver#didRedirectNavigation}, since a subsequent redirect will replace the
     * value.
     *
     * @return The status code of the redirect response.
     */
    public int redirectHttpStatusCode() {
        return mRedirectHttpStatusCode;
    }

    /**
     * Whether the navigation happened without changing document. Examples of same document
     * navigations are: - reference fragment navigations - pushState/replaceState - same page
     * history navigation
     */
    public boolean isSameDocument() {
        assert mStarted;
        return mIsSameDocument;
    }

    public @NetError int errorCode() {
        assert mStarted;
        return mErrorCode;
    }

    public @Nullable String errorDescription() {
        assert mStarted;
        return mErrorDescription;
    }

    /**
     * Whether the navigation has committed. Navigations that end up being downloads or return
     * 204/205 response codes do not commit (i.e. the WebContents stays at the existing URL). This
     * returns true for either successful commits or error pages that replace the previous page
     * (distinguished by |IsErrorPage|), and false for errors that leave the user on the previous
     * page.
     */
    public boolean hasCommitted() {
        assert mStarted;
        return mHasCommitted;
    }

    /**
     * Return the HTTP status code. This can be used after the response is received in
     * didFinishNavigationInPrimaryMainFrame()
     */
    public int httpStatusCode() {
        assert mStarted;
        return mHttpStatusCode;
    }

    /** Returns the page transition type. */
    public @PageTransition int pageTransition() {
        assert mStarted;
        return mPageTransition;
    }

    /** Returns true on same-document navigation with fragment change in the primary main frame. */
    public boolean isPrimaryMainFrameFragmentNavigation() {
        assert mStarted;
        return mIsPrimaryMainFrameFragmentNavigation;
    }

    /**
     * Whether the navigation resulted in an error page. Note that if an error page reloads, this
     * will return true even though GetNetErrorCode will be net::OK.
     */
    public boolean isErrorPage() {
        assert mStarted;
        return mIsErrorPage;
    }

    /**
     * Returns true if this navigation resulted in a download. Returns false if this navigation did
     * not result in a download, or if download status is not yet known for this navigation.
     * Download status is determined for a navigation when processing final (post redirect) HTTP
     * response headers.
     */
    public boolean isDownload() {
        assert mStarted;
        return mIsDownload;
    }

    /** Returns true if the navigation is a search. */
    public boolean isValidSearchFormUrl() {
        assert mStarted;
        return mIsValidSearchFormUrl;
    }

    /**
     * Get the Origin that initiated this navigation. May be null in the case of navigations
     * originating from the browser.
     */
    public @Nullable Origin getInitiatorOrigin() {
        assert mStarted;
        return mInitiatorOrigin;
    }

    /** True if the the navigation method is "POST". */
    public boolean isPost() {
        assert mStarted;
        return mIsPost;
    }

    /** True if the navigation was initiated by the user. */
    public boolean hasUserGesture() {
        assert mStarted;
        return mHasUserGesture;
    }

    /** Is the navigation a redirect (in which case URL is the "target" address). */
    public boolean isRedirect() {
        assert mStarted;
        return mIsRedirect;
    }

    /** True if the target URL can't be handled by Chrome's internal protocol handlers. */
    public boolean isExternalProtocol() {
        assert mStarted;
        return mIsExternalProtocol;
    }

    /** Get a unique ID for this navigation. */
    public long getNavigationId() {
        assert mStarted;
        return mNavigationId;
    }

    /*
     * Whether this navigation is activating an existing page (e.g. served from
     * the BackForwardCache or Prerender).
     */
    public boolean isPageActivation() {
        assert mStarted;
        return mIsPageActivation;
    }

    /** Whether this navigation was initiated by a page reload. */
    public boolean isReload() {
        return mIsReload;
    }

    /** Whether this navigation is a history navigation or not. */
    public boolean isHistory() {
        return mIsHistory;
    }

    /** Whether this navigation is a back history navigation or not (offset < 0). */
    public boolean isBack() {
        return mIsBack;
    }

    /** Whether this navigation is a back history navigation or not (offset > 0). */
    public boolean isForward() {
        return mIsForward;
    }

    /** Whether this navigation was initiated by a session restore. */
    public boolean isRestore() {
        return mIsRestore;
    }

    /** Return any user data which has been set on the NavigationHandle. */
    public UserDataHost getUserDataHost() {
        if (mUserDataHost == null) {
            mUserDataHost = new UserDataHost();
        }
        return mUserDataHost;
    }

    /** Sets the user data host. This should not be considered part of the content API. */
    public void setUserDataHost(@Nullable UserDataHost userDataHost) {
        mUserDataHost = userDataHost;
    }

    /** Whether the navigation is for PDF content. */
    public boolean isPdf() {
        assert mStarted;
        return mIsPdf;
    }

    /** MIME type of the page. */
    public String getMimeType() {
        assert mStarted;
        return assumeNonNull(mMimeType);
    }

    /** A navigation is always taking place inside of a WebContents, so this will never be null. */
    public WebContents getWebContents() {
        assert mStarted;
        return assumeNonNull(mWebContents);
    }

    /*
     * The Page that the navigation commits into. Set to null if the navigation doesn't commit or
     * result in a Page (e.g. 204/download)
     */
    public @Nullable Page getCommittedPage() {
        return mCommittedPage;
    }

    /** Returns the number of duplicate navigations ignored during this navigation. */
    public int getIgnoredDuplicateNavigationCount() {
        return mIgnoredDuplicateNavigationCount;
    }

    /** Returns the most recent {@link NavigationState} */
    @AnyThread
    public NavigationState getMostRecentNavigationState() {
        return mMostRecentNavigationState;
    }

    /** Take a snapshot of the current state of NavigationHandle */
    private void takeNavigationStateSnapshot() {
        PageState committedPageState =
                mCommittedPage == null ? null : mCommittedPage.getMostRecentPageState();

        mMostRecentNavigationState =
                new NavigationState(
                        mUrl,
                        mIsRendererInitiated,
                        mIsSameDocument,
                        mIsReload,
                        mIsHistory,
                        mIsRestore,
                        mIsBack,
                        mIsForward,
                        mHasCommitted,
                        mIsErrorPage,
                        mNavigationStartMs,
                        mHttpStatusCode,
                        mErrorCode,
                        mErrorDescription,
                        mResponseHeaders,
                        mStarted,
                        committedPageState,
                        this);
    }
}
