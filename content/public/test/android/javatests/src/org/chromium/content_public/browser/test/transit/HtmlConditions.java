// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content_public.browser.test.transit;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.graphics.Rect;

import org.json.JSONArray;
import org.json.JSONException;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.ConditionStatusWithResult;
import org.chromium.base.test.transit.ConditionWithResult;
import org.chromium.base.test.transit.InstrumentationThreadCondition;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.GlobalRenderFrameHostId;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.DOMUtils;

import java.util.Objects;
import java.util.concurrent.TimeoutException;
import java.util.function.Supplier;

/** {@link Condition}s related to HTML DOM Elements. */
@NullMarked
public class HtmlConditions {
    /**
     * Fulfilled when the first DOM Element matching the given {@link HtmlElementSpec} exists and
     * has non-zero bounds in a WebContents that isn't hidden or destroyed.
     *
     * <p>If {@code inViewport} is true, the DOM Element also needs to intersect the viewport.
     *
     * <p>Polls asynchronously via {@link WebContents#evaluateJavaScriptForTests} and opts out of
     * {@link #shouldRunInPreCheck()} (single-shot {@link #check()} is not supported when JS
     * evaluation is needed).
     */
    public static class DisplayedCondition extends ConditionWithResult<Rect> {
        private final HtmlElementSpec mSpec;
        private final Supplier<@Nullable WebContents> mWebContentsSupplier;
        private final @Nullable HtmlElement mOwner;
        private final AsyncJsPoller mPoller;

        public DisplayedCondition(
                Supplier<@Nullable WebContents> webContentsSupplier,
                HtmlElementSpec spec,
                boolean inViewport) {
            this(webContentsSupplier, spec, inViewport, /* owner= */ null);
        }

        DisplayedCondition(
                Supplier<@Nullable WebContents> webContentsSupplier,
                HtmlElementSpec spec,
                boolean inViewport,
                @Nullable HtmlElement owner) {
            super(/* isRunOnUiThread= */ true);
            mWebContentsSupplier = dependOnSupplier(webContentsSupplier, "WebContents");
            mSpec = spec;
            mOwner = owner;
            mPoller = new AsyncJsPoller(spec.getSelectorJs(), inViewport, true);
        }

        @Override
        public boolean shouldRunInPreCheck() {
            return false;
        }

        @Override
        public void onStopMonitoring() {
            super.onStopMonitoring();
            ThreadUtils.runOnUiThreadBlocking(mPoller::reset);
        }

        @Override
        protected ConditionStatusWithResult<Rect> resolveWithSuppliers() throws JSONException {
            WebContents webContents = assumeNonNull(mWebContentsSupplier.get());
            if (isDestroyedOrHiddenOnUiThread(webContents)) {
                mPoller.reset();
                if (mOwner != null) mOwner.setMatchedFrame(null, null);
                return notFulfilled("WebContents destroyed or hidden").withoutResult();
            }
            ConditionStatusWithResult<Rect> result = mPoller.poll(webContents);
            if (mOwner != null) {
                boolean ok = result.getStatus().isFulfilled();
                mOwner.setMatchedFrame(ok ? webContents : null, ok ? mPoller.mFrameId : null);
            }
            return result;
        }

        @Override
        public String buildDescription() {
            return String.format(
                    "DOM element with %s is displayed%s",
                    mSpec.getDescription(), mPoller.mInViewport ? " in the viewport" : "");
        }
    }

    /**
     * Fulfilled when the first DOM Element matching the given {@link HtmlElementSpec} doesn't exist
     * or has zero bounds, or when the WebContents is null, destroyed, hidden, or has no live main
     * frame.
     *
     * <p>If {@code inViewport} is true, also fulfilled when the DOM Element doesn't intersect the
     * viewport. Polls asynchronously like {@link DisplayedCondition}.
     */
    public static class NotDisplayedCondition extends UiThreadCondition {
        private final HtmlElementSpec mSpec;
        private final Supplier<@Nullable WebContents> mWebContentsSupplier;
        private final @Nullable HtmlElement mOwner;
        private final AsyncJsPoller mPoller;

        public NotDisplayedCondition(
                Supplier<@Nullable WebContents> webContentsSupplier,
                HtmlElementSpec spec,
                boolean inViewport) {
            this(webContentsSupplier, spec, inViewport, /* owner= */ null);
        }

        NotDisplayedCondition(
                Supplier<@Nullable WebContents> webContentsSupplier,
                HtmlElementSpec spec,
                boolean inViewport,
                @Nullable HtmlElement owner) {
            // Do not depend on purpose since if WebContents are not available, this Condition is
            // considered fulfilled.
            mWebContentsSupplier = webContentsSupplier;
            mSpec = spec;
            mOwner = owner;
            mPoller = new AsyncJsPoller(spec.getSelectorJs(), inViewport, false);
        }

        @Override
        public boolean shouldRunInPreCheck() {
            return false;
        }

        @Override
        public void onStopMonitoring() {
            super.onStopMonitoring();
            ThreadUtils.runOnUiThreadBlocking(mPoller::reset);
        }

        @Override
        public String buildDescription() {
            return String.format(
                    "No DOM element with %s is displayed%s",
                    mSpec.getDescription(), mPoller.mInViewport ? " in the viewport" : "");
        }

        @Override
        protected ConditionStatus checkWithSuppliers() throws JSONException {
            WebContents webContents = mWebContentsSupplier.get();
            if (webContents == null) {
                mPoller.reset();
                return fulfilled("null webContents");
            }
            if (isDestroyedOrHiddenOnUiThread(webContents)) {
                mPoller.reset();
                return fulfilled("WebContents destroyed or hidden");
            }
            RenderFrameHost mainFrame = webContents.getMainFrame();
            GlobalRenderFrameHostId frameId =
                    mainFrame != null ? mainFrame.getGlobalRenderFrameHostId() : null;
            if (mOwner != null && mOwner.didMainFrameChange(webContents, frameId)) {
                mPoller.reset();
                return fulfilled("WebContents or main frame changed");
            }
            return mPoller.poll(webContents).getStatus();
        }
    }

    /**
     * Fulfilled when the first DOM Element matching the given {@link HtmlElementSpec} exists and
     * its string property (e.g. {@code value}, {@code textContent}) or attribute (via {@link
     * #forAttribute}) equals {@code expected} in a WebContents that isn't hidden or destroyed.
     */
    public static class StringPropertyCondition extends InstrumentationThreadCondition {
        private final Supplier<@Nullable WebContents> mWebContentsSupplier;
        private final HtmlElementSpec mSpec;
        private final String mName;
        private final String mExpected;
        private final boolean mIsAttribute;

        public StringPropertyCondition(
                Supplier<@Nullable WebContents> webContentsSupplier,
                HtmlElementSpec spec,
                String propertyName,
                String expected) {
            this(webContentsSupplier, spec, propertyName, expected, /* isAttribute= */ false);
        }

        /**
         * Creates a condition checking that DOM attribute {@code attributeName} equals expected.
         */
        public static StringPropertyCondition forAttribute(
                Supplier<@Nullable WebContents> webContentsSupplier,
                HtmlElementSpec spec,
                String attributeName,
                String expected) {
            return new StringPropertyCondition(
                    webContentsSupplier, spec, attributeName, expected, /* isAttribute= */ true);
        }

        private StringPropertyCondition(
                Supplier<@Nullable WebContents> webContentsSupplier,
                HtmlElementSpec spec,
                String name,
                String expected,
                boolean isAttribute) {
            mWebContentsSupplier = dependOnSupplier(webContentsSupplier, "WebContents");
            mSpec = spec;
            mName = name;
            mExpected = expected;
            mIsAttribute = isAttribute;
        }

        @Override
        protected ConditionStatus checkWithSuppliers() throws TimeoutException {
            WebContents webContents = assumeNonNull(mWebContentsSupplier.get());
            if (isDestroyedOrHidden(webContents)) {
                return notFulfilled("WebContents destroyed or hidden");
            }
            String actual =
                    mIsAttribute
                            ? DOMUtils.getNodeAttributeByJsOrNull(
                                    webContents, mSpec.getSelectorJs(), mName)
                            : DOMUtils.getNodeFieldByJsOrNull(
                                    webContents, mSpec.getSelectorJs(), mName);
            if (actual == null) {
                String member = mIsAttribute ? "attribute " + mName : mName;
                return notFulfilled("Element not found or %s is null", member);
            }
            return whetherEquals(mExpected, actual);
        }

        @Override
        public String buildDescription() {
            if (mIsAttribute) {
                return String.format(
                        "DOM element with %s has attribute \"%s\" = \"%s\"",
                        mSpec.getDescription(), mName, mExpected);
            }
            return String.format(
                    "DOM element with %s has %s \"%s\"", mSpec.getDescription(), mName, mExpected);
        }
    }

    private static final class AsyncJsPoller {
        private static final String GEOMETRY_SCRIPT_BODY =
                """
                  if (!node) return null;
                  var w = Math.round(node.offsetWidth), h = Math.round(node.offsetHeight);
                  var x = -window.scrollX, y = -window.scrollY, cur = node;
                  do { x += cur.offsetLeft; y += cur.offsetTop; } while (cur = cur.offsetParent);
                  if (boundsOnly || !(w > 0 && h > 0)) return [Math.round(x), Math.round(y), w, h];
                  if (!window.visualViewport) return 'no_viewport';
                  var r = node.getBoundingClientRect(), v = window.visualViewport;
                  return [Math.round(x), Math.round(y), w, h, Math.round(r.left),
                    Math.round(r.top), Math.round(r.right), Math.round(r.bottom),
                    Math.round(v.width), Math.round(v.height)];
                })();\
                """;

        private final String mScript;
        private final boolean mInViewport;
        private final boolean mExpectDisplayed;
        private @Nullable WebContents mWebContents;
        private @Nullable GlobalRenderFrameHostId mFrameId;
        private int mGeneration;
        private boolean mInFlight;
        private @Nullable String mLastJson;

        AsyncJsPoller(String selectorJs, boolean inViewport, boolean expectDisplayed) {
            mScript =
                    "(function() { var node = ("
                            + selectorJs
                            + "); var boundsOnly = "
                            + !inViewport
                            + ";\n"
                            + GEOMETRY_SCRIPT_BODY;
            mInViewport = inViewport;
            mExpectDisplayed = expectDisplayed;
        }

        ConditionStatusWithResult<Rect> poll(WebContents webContents) throws JSONException {
            RenderFrameHost mainFrame = webContents.getMainFrame();
            if (mainFrame == null || !mainFrame.isRenderFrameLive()) {
                reset();
                ConditionStatus status =
                        mExpectDisplayed
                                ? Condition.awaiting("Waiting for live main frame")
                                : Condition.fulfilled("No live main frame");
                return status.withoutResult();
            }
            GlobalRenderFrameHostId frameId = mainFrame.getGlobalRenderFrameHostId();
            if (webContents != mWebContents || !Objects.equals(frameId, mFrameId)) {
                reset();
                mWebContents = webContents;
                mFrameId = frameId;
            }
            if (!mInFlight) {
                int generation = mGeneration;
                mInFlight = true;
                webContents.evaluateJavaScriptForTests(
                        mScript,
                        json -> {
                            if (generation == mGeneration) {
                                mInFlight = false;
                                mLastJson = json;
                            }
                        });
            }
            String json = mLastJson;
            return json == null
                    ? Condition.awaiting("Waiting for JS evaluation").withoutResult()
                    : evaluateGeometry(json, mInViewport, mExpectDisplayed);
        }

        void reset() {
            mGeneration++;
            mWebContents = null;
            mFrameId = null;
            mInFlight = false;
            mLastJson = null;
        }
    }

    private static ConditionStatusWithResult<Rect> evaluateGeometry(
            String json, boolean inViewport, boolean expectDisplayed) throws JSONException {
        String trimmed = json.trim();
        if ("null".equals(trimmed)) {
            return Condition.whether(!expectDisplayed, "Element not found").withoutResult();
        }
        if ("\"no_viewport\"".equals(trimmed)) {
            ConditionStatus status =
                    expectDisplayed
                            ? Condition.error("window.visualViewport is null")
                            : Condition.fulfilled("window.visualViewport is null");
            return status.withoutResult();
        }
        JSONArray a = new JSONArray(trimmed);
        Rect bounds =
                new Rect(
                        a.getInt(0),
                        a.getInt(1),
                        a.getInt(0) + a.getInt(2),
                        a.getInt(1) + a.getInt(3));
        boolean displayed;
        String message;
        if (bounds.isEmpty() || !inViewport) {
            displayed = !bounds.isEmpty();
            message = "Bounds: " + bounds.toShortString();
        } else {
            Rect clientRect = new Rect(a.getInt(4), a.getInt(5), a.getInt(6), a.getInt(7));
            Rect viewport = new Rect(0, 0, a.getInt(8), a.getInt(9));
            displayed = Rect.intersects(clientRect, viewport);
            message =
                    String.format(
                            "Bounds: %s, client rect: %s, viewport: %s",
                            bounds.toShortString(),
                            clientRect.toShortString(),
                            viewport.toShortString());
        }
        ConditionStatus status = Condition.whether(displayed == expectDisplayed, message);
        return displayed && expectDisplayed ? status.withResult(bounds) : status.withoutResult();
    }

    // A hidden WebContents (e.g. the opener after a link opened a new tab) still lays out its DOM.
    private static boolean isDestroyedOrHidden(WebContents webContents) {
        return ThreadUtils.runOnUiThreadBlocking(() -> isDestroyedOrHiddenOnUiThread(webContents));
    }

    private static boolean isDestroyedOrHiddenOnUiThread(WebContents webContents) {
        return webContents.isDestroyed() || webContents.getVisibility() == Visibility.HIDDEN;
    }
}
