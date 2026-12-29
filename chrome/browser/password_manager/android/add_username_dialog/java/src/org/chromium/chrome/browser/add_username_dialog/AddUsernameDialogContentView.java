// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.add_username_dialog;

import android.content.Context;
import android.util.AttributeSet;
import android.widget.LinearLayout;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.password_manager.shared_ui.TextInputEditTextNoAutofill;
import org.chromium.components.browser_ui.widget.FadingEdgeScrollView;
import org.chromium.ui.text.EmptyTextWatcher;

@NullMarked
public class AddUsernameDialogContentView extends LinearLayout {
    private @Nullable Callback<String> mUsernameChangedCallback;

    public AddUsernameDialogContentView(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        FadingEdgeScrollView scrollView = findViewById(R.id.add_username_dialog_scroll_view);
        scrollView.disableScrollbarOnTablet();

        TextInputEditTextNoAutofill usernameInput = findViewById(R.id.username);
        usernameInput.addTextChangedListener(
                new EmptyTextWatcher() {
                    @Override
                    public void onTextChanged(CharSequence username, int i, int i1, int i2) {
                        assert mUsernameChangedCallback != null;
                        mUsernameChangedCallback.onResult(username.toString());
                    }
                });
        usernameInput.requestFocus();
    }

    void setPassword(String password) {
        TextInputEditTextNoAutofill passwordInput = findViewById(R.id.password);
        passwordInput.setText(password);
    }

    void setUsernameChangedCallback(Callback<String> callback) {
        mUsernameChangedCallback = callback;
    }
}
