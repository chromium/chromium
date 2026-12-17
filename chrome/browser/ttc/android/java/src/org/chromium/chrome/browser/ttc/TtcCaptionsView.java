// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import android.content.res.Resources;
import android.text.TextUtils;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.widget.ScrollView;
import android.widget.TextView;

import org.chromium.build.annotations.NullMarked;

/**
 * The TTC captions on large screens: a dark bar centered at the bottom of the content area showing
 * the current exchange, what the user said and the model's reply, newest text in view, see {@link
 * TtcCaptionsScrollView}. Shows only while it has text and {@link #setShown} allows it.
 */
@NullMarked
class TtcCaptionsView {
    private final ViewGroup mParent;
    private final ScrollView mView;
    private final TextView mUserText;
    private final TextView mModelText;
    private boolean mShown;

    /**
     * Inflates the captions, hidden, in place of {@code stub}, so that they're drawn where it is
     * among its siblings, e.g. below the bottom sheet and the tab switcher.
     */
    static TtcCaptionsView create(ViewStub stub) {
        // Not ViewStub#inflate(), which would give the captions the stub's layout params, dropping
        // the gravity and margins from ttc_captions.xml.
        ViewGroup parent = (ViewGroup) stub.getParent();
        ScrollView view =
                (ScrollView)
                        LayoutInflater.from(parent.getContext())
                                .inflate(R.layout.ttc_captions, parent, false);
        int index = parent.indexOfChild(stub);
        parent.removeViewInLayout(stub);
        parent.addView(view, index);
        return new TtcCaptionsView(parent, view);
    }

    private TtcCaptionsView(ViewGroup parent, ScrollView view) {
        mParent = parent;
        mView = view;
        mUserText = view.findViewById(R.id.ttc_captions_user);
        mModelText = view.findViewById(R.id.ttc_captions_model);
    }

    /** Whether the captions may show, e.g. while the session UI shows in this window. */
    void setShown(boolean shown) {
        mShown = shown;
        updateVisibility();
    }

    /** Shows {@code userText} and {@code modelText}, each on its own line when non-empty. */
    void setTranscripts(String userText, String modelText) {
        Resources res = mView.getResources();
        setLine(mUserText, userText, R.string.ttc_captions_user, res);
        setLine(mModelText, modelText, R.string.ttc_captions_model, res);
        updateVisibility();
    }

    void destroy() {
        mParent.removeView(mView);
    }

    View getViewForTesting() {
        return mView;
    }

    private void updateVisibility() {
        boolean hasText =
                mUserText.getVisibility() == View.VISIBLE
                        || mModelText.getVisibility() == View.VISIBLE;
        mView.setVisibility(mShown && hasText ? View.VISIBLE : View.GONE);
    }

    private static void setLine(TextView line, String text, int formatResId, Resources res) {
        boolean show = !TextUtils.isEmpty(text);
        line.setVisibility(show ? View.VISIBLE : View.GONE);
        line.setText(show ? res.getString(formatResId, text) : "");
    }
}
