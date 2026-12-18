// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.page;

import com.google.errorprone.annotations.CheckReturnValue;

import org.chromium.base.test.transit.Conditions;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.webapps.WebappActivity;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.transit.FrameInfoUpdatedCondition;
import org.chromium.content_public.browser.test.transit.WebContentsElementProvider;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;

import java.util.concurrent.TimeoutException;

/** The screen that shows a web page within a {@link WebappActivity} (Webapp or WebAPK). */
@NullMarked
public class WebappPageStation extends BasePageStation<WebappActivity>
        implements WebContentsElementProvider {
    public final Element<WebContents> webContentsElement;

    public static Builder<WebappPageStation> newBuilder() {
        return new Builder<>(WebappPageStation::new);
    }

    /**
     * Builder for a webapp page at |url|. Matched as a substring, so a path is enough, e.g. when
     * the test server port may vary.
     */
    public static Builder<WebappPageStation> at(String url) {
        return newBuilder().withExpectedUrlSubstring(url);
    }

    protected WebappPageStation(Config config) {
        super(WebappActivity.class, config);

        // Allow subclasses because WebAPKs can launch as SameTaskWebApkActivity.
        assert mActivityElement != null;
        mActivityElement.allowSubclasses();

        webContentsElement =
                declareEnterConditionAsElement(new WebContentsPresentCondition(loadedTabElement));
        declareEnterCondition(new FrameInfoUpdatedCondition(webContentsElement));
        declareEnterCondition(
                Conditions.booleanCondition(
                        "Webapp splash screen is hidden",
                        mActivityElement,
                        activity ->
                                activity.getSplashControllerSupplier()
                                        .get()
                                        .wasSplashScreenHiddenForTests()));
    }

    @Override
    public Element<WebContents> getWebContentsElement() {
        return webContentsElement;
    }

    /** Starts a Transition triggered by running |jsCode| in the WebContents. */
    @CheckReturnValue
    public TripBuilder runJsTo(String jsCode) {
        return runTo(
                () -> {
                    try {
                        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                webContentsElement.value(), jsCode);
                    } catch (TimeoutException e) {
                        throw new RuntimeException(e);
                    }
                });
    }
}
