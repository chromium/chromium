// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.page;

import org.chromium.base.test.transit.Element;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.transit.FrameInfoUpdatedCondition;
import org.chromium.content_public.browser.test.transit.WebContentsElementProvider;

/** The screen that shows a web or native page within a Custom Tab. */
public class CctPageStation extends BasePageStation<CustomTabActivity>
        implements WebContentsElementProvider {
    public Element<WebContents> webContentsElement;

    public static Builder<CctPageStation> newBuilder() {
        return new Builder<>(CctPageStation::new);
    }

    protected CctPageStation(Config config) {
        super(CustomTabActivity.class, config);

        // Allow subclasses because Partial Custom Tabs are launched as
        // TranslucentCustomTabActivity.
        mActivityElement.allowSubclasses();

        // TODO(crbug.com/413111192): Support native CCT pages, e.g. PDF pages.
        webContentsElement =
                declareEnterConditionAsElement(new WebContentsPresentCondition(loadedTabElement));
        declareEnterCondition(new FrameInfoUpdatedCondition(webContentsElement));
    }

    @Override
    public Element<WebContents> getWebContentsElement() {
        return webContentsElement;
    }

    /** Loads a |url| in the same tab and waits to transition to a new CctPageStation. */
    public CctPageStation loadPageProgrammatically(String url) {
        return loadPageProgrammatically(url, newBuilder());
    }
}
