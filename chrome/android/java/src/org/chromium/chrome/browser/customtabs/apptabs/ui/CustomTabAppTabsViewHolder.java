// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs.ui;

import android.content.Context;
import android.view.LayoutInflater;
import android.view.ViewGroup;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.R;

/**
 * View holder for the full-screen Tabbed Custom Tabs switcher container.
 *
 * <p>Inflates {@code R.layout.cct_app_tabs_switcher} (unattached initially) for use as the content
 * view of the tab switcher activity, and exposes the {@code TabListEditorCoordinator} host slot.
 */
@NullMarked
public class CustomTabAppTabsViewHolder {
    private final ViewGroup mRootView;
    private final ViewGroup mEditorContainer;

    /**
     * Inflates the full-screen CCT Tab Switcher layout (initially unattached).
     *
     * @param context The {@link Context} used to inflate the layout.
     */
    public CustomTabAppTabsViewHolder(Context context) {
        ThreadUtils.assertOnUiThread();
        mRootView =
                (ViewGroup)
                        LayoutInflater.from(context)
                                .inflate(R.layout.cct_app_tabs_switcher, /* root= */ null);
        mEditorContainer = mRootView.findViewById(R.id.cct_app_tabs_editor_container);
    }

    /** Returns the full-screen root container view (initially unattached). */
    public ViewGroup getRootView() {
        return mRootView;
    }

    /** Returns the container hosting the full-screen {@code TabListEditorLayout}. */
    public ViewGroup getEditorContainer() {
        return mEditorContainer;
    }
}
