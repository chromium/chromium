// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;

/**
 * Common interface for state retention delegates (such as scroll position and form data) plugged
 * into {@link HandoffController}.
 */
@NullMarked
interface HandoffRetentionDelegate extends Destroyable {
    /** Mutable state container populated by each retention delegate when Handoff is requested. */
    class HandoffStateBuilder {
        private String mUrl;
        private byte @Nullable [] mPageContext;

        HandoffStateBuilder(String url) {
            mUrl = url;
        }

        void setUrl(String url) {
            mUrl = url;
        }

        String getUrl() {
            return mUrl;
        }

        void setPageContext(byte @Nullable [] pageContext) {
            mPageContext = pageContext;
        }

        byte @Nullable [] getPageContext() {
            return mPageContext;
        }
    }

    /** Contributes this delegate's retained state to {@code builder} for {@code tab}. */
    void populateHandoffData(Tab tab, HandoffStateBuilder builder);

    @Override
    default void destroy() {}
}
