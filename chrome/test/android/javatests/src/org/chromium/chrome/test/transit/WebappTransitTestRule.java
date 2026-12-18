// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit;

import android.content.Intent;

import org.junit.rules.TestRule;
import org.junit.runner.Description;
import org.junit.runners.model.Statement;

import org.chromium.base.test.transit.EntryPointSentinelStation;
import org.chromium.base.test.transit.TrafficControl;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.webapps.WebappActivity;
import org.chromium.chrome.browser.webapps.WebappActivityTestRule;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.WebappPageStation;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.net.test.EmbeddedTestServerRule;

import java.util.List;

/** Rule for integration tests that start a new {@link WebappActivity}. */
@NullMarked
public class WebappTransitTestRule implements TestRule {
    private final WebappActivityTestRule mActivityTestRule;

    public WebappTransitTestRule() {
        mActivityTestRule = new WebappActivityTestRule();
    }

    @Override
    public Statement apply(Statement statement, Description description) {
        Statement thisStatement =
                new Statement() {
                    @Override
                    public void evaluate() throws Throwable {
                        try {
                            statement.evaluate();
                        } finally {
                            WebappActivity activity = mActivityTestRule.getActivity();
                            if (activity != null) {
                                TrafficControl.hopOffActivities(List.of(activity));
                            }
                        }
                    }
                };
        return mActivityTestRule.apply(thisStatement, description);
    }

    public WebappActivityTestRule getActivityTestRule() {
        return mActivityTestRule;
    }

    /**
     * Start the test in a {@link WebappActivity} with {@code intent}.
     *
     * @return the active entry {@link WebappPageStation}
     */
    public WebappPageStation startWebappActivity(Intent intent) {
        return startWebappActivity(intent, WebappPageStation.newBuilder());
    }

    /**
     * Start the test in a {@link WebappActivity} configured by {@code builder}, e.g. to enter
     * Facilities or expect a redirected URL. The builder is always treated as an entry point:
     * {@code asEntryPoint()} is applied, and if no expected URL substring is set on {@code
     * builder}, {@link WebappConstants#EXTRA_URL} from {@code intent} is used when present.
     *
     * @return the active entry {@link WebappPageStation}
     */
    public WebappPageStation startWebappActivity(
            Intent intent, BasePageStation.Builder<WebappPageStation> builder) {
        String startUrl = intent.getStringExtra(WebappConstants.EXTRA_URL);
        if (startUrl != null) {
            builder.withDefaultExpectedUrlSubstring(startUrl);
        }
        EntryPointSentinelStation sentinel = new EntryPointSentinelStation();
        sentinel.setAsEntryPoint();

        return sentinel.runTo(() -> mActivityTestRule.launchActivity(intent))
                .reach(builder.asEntryPoint());
    }

    public Intent createIntent() {
        return mActivityTestRule.createIntent();
    }

    public void addTwaExtrasToIntent(Intent intent) {
        mActivityTestRule.addTwaExtrasToIntent(intent);
    }

    public WebappActivity getActivity() {
        return mActivityTestRule.getActivity();
    }

    public EmbeddedTestServer getTestServer() {
        return mActivityTestRule.getTestServer();
    }

    public EmbeddedTestServerRule getEmbeddedTestServerRule() {
        return mActivityTestRule.getEmbeddedTestServerRule();
    }
}
