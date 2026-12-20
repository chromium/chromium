// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.pdf;

import android.text.Editable;
import android.text.Layout;
import android.text.TextUtils;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.core.view.AccessibilityDelegateCompat;
import androidx.core.view.ViewCompat;
import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;

import org.chromium.base.Callback;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.KeyNavigationUtil;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.EmptyTextWatcher;

import java.util.Locale;

/** View binder for the PDF toolbar. */
@NullMarked
class PdfToolbarViewBinder {
    private static final View.OnLayoutChangeListener sTitleLayoutChangeListener =
            (v, left, top, right, bottom, oldLeft, oldTop, oldRight, oldBottom) -> {
                if (v instanceof TextView title) {
                    updateTitleTooltip(title);
                }
            };

    /**
     * Binds the model to the view.
     *
     * @param model The PropertyModel.
     * @param view The PdfToolbar view.
     * @param key The PropertyKey that changed.
     */
    static void bind(PropertyModel model, PdfToolbar view, PropertyKey key) {
        if (PdfToolbarProperties.CURRENT_PAGE_NUMBER == key) {
            TextView currentPage = view.findViewById(R.id.current_page);
            if (!currentPage.isFocused()) {
                currentPage.setText(
                        String.valueOf(model.get(PdfToolbarProperties.CURRENT_PAGE_NUMBER)));
            }
        } else if (PdfToolbarProperties.TOTAL_PAGE_COUNT == key) {
            TextView pageCount = view.findViewById(R.id.page_count);
            pageCount.setText(String.valueOf(model.get(PdfToolbarProperties.TOTAL_PAGE_COUNT)));
        } else if (PdfToolbarProperties.ZOOM_LEVEL == key) {
            EditText zoomValue = view.findViewById(R.id.zoom_value);
            if (!zoomValue.isFocused()) {
                zoomValue.setText(formatZoomPercentage(model));
            }
        } else if (PdfToolbarProperties.ON_CLICK_LISTENER == key) {
            View.OnClickListener listener = model.get(PdfToolbarProperties.ON_CLICK_LISTENER);
            view.findViewById(R.id.zoom_increase_button).setOnClickListener(listener);
            view.findViewById(R.id.zoom_decrease_button).setOnClickListener(listener);
            view.findViewById(R.id.fit_to_page_button).setOnClickListener(listener);
            view.findViewById(R.id.download_button).setOnClickListener(listener);
            view.findViewById(R.id.print_button).setOnClickListener(listener);
            view.findViewById(R.id.done_button).setOnClickListener(listener);
            view.findViewById(R.id.edit_button).setOnClickListener(listener);
        } else if (PdfToolbarProperties.TITLE == key) {
            TextView title = view.findViewById(R.id.pdf_title);
            String titleText = model.get(PdfToolbarProperties.TITLE);
            title.setText(titleText);
            title.removeOnLayoutChangeListener(sTitleLayoutChangeListener);
            title.addOnLayoutChangeListener(sTitleLayoutChangeListener);
            updateTitleTooltip(title);
        } else if (PdfToolbarProperties.ZOOM_DECREASE_BUTTON_ENABLED == key) {
            view.findViewById(R.id.zoom_decrease_button)
                    .setEnabled(model.get(PdfToolbarProperties.ZOOM_DECREASE_BUTTON_ENABLED));
        } else if (PdfToolbarProperties.ZOOM_INCREASE_BUTTON_ENABLED == key) {
            view.findViewById(R.id.zoom_increase_button)
                    .setEnabled(model.get(PdfToolbarProperties.ZOOM_INCREASE_BUTTON_ENABLED));
        } else if (PdfToolbarProperties.PAGE_NUMBER_EDIT_LISTENER == key) {
            EditText currentPage = view.findViewById(R.id.current_page);
            ViewCompat.setAccessibilityDelegate(
                    currentPage,
                    new AccessibilityDelegateCompat() {
                        @Override
                        public void onInitializeAccessibilityNodeInfo(
                                View host, AccessibilityNodeInfoCompat info) {
                            super.onInitializeAccessibilityNodeInfo(host, info);
                            int current = model.get(PdfToolbarProperties.CURRENT_PAGE_NUMBER);
                            int total = model.get(PdfToolbarProperties.TOTAL_PAGE_COUNT);
                            String desc =
                                    host.getContext()
                                            .getString(R.string.pdf_page_number, current, total);
                            info.setStateDescription(desc);
                        }
                    });
            Callback<Integer> listener = model.get(PdfToolbarProperties.PAGE_NUMBER_EDIT_LISTENER);
            currentPage.setOnFocusChangeListener(
                    (v, hasFocus) -> {
                        if (!hasFocus) {
                            String text = currentPage.getText().toString();
                            boolean isSuccess = false;
                            if (!text.isEmpty()) {
                                try {
                                    int pageNumber = Integer.parseInt(text);
                                    int totalPageCount =
                                            model.get(PdfToolbarProperties.TOTAL_PAGE_COUNT);
                                    if (pageNumber >= 1 && pageNumber <= totalPageCount) {
                                        listener.onResult(pageNumber);
                                        isSuccess = true;
                                    }
                                } catch (NumberFormatException e) {
                                    isSuccess = false;
                                }
                            }
                            // If the input was invalid, reset the text to the current page
                            if (!isSuccess) {
                                int currentFallback =
                                        model.get(PdfToolbarProperties.CURRENT_PAGE_NUMBER);
                                currentPage.setText(String.valueOf(currentFallback));
                            }
                            // Hide soft keyboard
                            KeyboardUtils.hideAndroidSoftKeyboard(currentPage);
                        }
                    });

            bindSubmitActions(currentPage);
        } else if (PdfToolbarProperties.ZOOM_EDIT_LISTENER == key) {
            EditText zoomValue = view.findViewById(R.id.zoom_value);
            ViewCompat.setAccessibilityDelegate(
                    zoomValue,
                    new AccessibilityDelegateCompat() {
                        @Override
                        public void onInitializeAccessibilityNodeInfo(
                                View host, AccessibilityNodeInfoCompat info) {
                            super.onInitializeAccessibilityNodeInfo(host, info);
                            int zoomPercentage =
                                    Math.round(model.get(PdfToolbarProperties.ZOOM_LEVEL) * 100);
                            String desc =
                                    host.getContext()
                                            .getString(
                                                    R.string.page_zoom_level_label, zoomPercentage);
                            info.setStateDescription(desc);
                        }
                    });
            Callback<Integer> listener = model.get(PdfToolbarProperties.ZOOM_EDIT_LISTENER);
            boolean[] isEditedWhileFocused = new boolean[1];
            zoomValue.addTextChangedListener(
                    new EmptyTextWatcher() {
                        @Override
                        public void afterTextChanged(Editable s) {
                            if (zoomValue.isFocused()) {
                                isEditedWhileFocused[0] = true;
                            }
                        }
                    });
            zoomValue.setOnFocusChangeListener(
                    (v, hasFocus) -> {
                        if (hasFocus) {
                            isEditedWhileFocused[0] = false;
                            return;
                        }
                        if (isEditedWhileFocused[0]) {
                            isEditedWhileFocused[0] = false;
                            int zoomPercentage =
                                    parseZoomPercentage(zoomValue.getText().toString());
                            if (zoomPercentage >= 0 && listener != null) {
                                listener.onResult(zoomPercentage);
                            }
                        }
                        zoomValue.setText(formatZoomPercentage(model));
                        KeyboardUtils.hideAndroidSoftKeyboard(zoomValue);
                    });
            bindSubmitActions(zoomValue);
        } else if (PdfToolbarProperties.SHOW_FIT_TO_PAGE_ICON == key) {
            ImageView fitToPageButton = view.findViewById(R.id.fit_to_page_button);
            if (model.get(PdfToolbarProperties.SHOW_FIT_TO_PAGE_ICON)) {
                fitToPageButton.setImageResource(R.drawable.ic_fit_page_height_24dp);
                String fitPage = view.getContext().getString(R.string.pdf_fit_page);
                fitToPageButton.setContentDescription(fitPage);
                fitToPageButton.setTooltipText(fitPage);
            } else {
                fitToPageButton.setImageResource(R.drawable.ic_fit_page_width_24dp);
                String fitWidth = view.getContext().getString(R.string.pdf_fit_width);
                fitToPageButton.setContentDescription(fitWidth);
                fitToPageButton.setTooltipText(fitWidth);
            }
        } else if (PdfToolbarProperties.DOWNLOAD_BUTTON_VISIBLE == key) {
            view.setDownloadButtonVisible(model.get(PdfToolbarProperties.DOWNLOAD_BUTTON_VISIBLE));
        } else if (PdfToolbarProperties.DONE_BUTTON_VISIBLE == key) {
            view.setDoneButtonVisible(model.get(PdfToolbarProperties.DONE_BUTTON_VISIBLE));

        } else if (PdfToolbarProperties.FIT_TO_PAGE_BUTTON_VISIBLE == key) {
            view.setFitToPageButtonVisible(
                    model.get(PdfToolbarProperties.FIT_TO_PAGE_BUTTON_VISIBLE));
        } else if (PdfToolbarProperties.ZOOM_CONTROLS_VISIBLE == key) {
            view.setZoomControlsVisible(model.get(PdfToolbarProperties.ZOOM_CONTROLS_VISIBLE));
        } else if (PdfToolbarProperties.PAGE_NAV_AND_EDIT_VISIBLE == key) {
            view.setPageNavAndEditVisible(
                    model.get(PdfToolbarProperties.PAGE_NAV_AND_EDIT_VISIBLE));
        } else if (PdfToolbarProperties.EDIT_MODE_ACTIVE == key) {
            View editButton = view.findViewById(R.id.edit_button);
            editButton.setSelected(model.get(PdfToolbarProperties.EDIT_MODE_ACTIVE));
        } else if (PdfToolbarProperties.MENU_BUTTON_DELEGATE == key) {
            ListMenuButton moreMenuButton = view.findViewById(R.id.more_menu_button);
            moreMenuButton.setDelegate(
                    model.get(PdfToolbarProperties.MENU_BUTTON_DELEGATE),
                    /* overrideOnClickListener= */ true);
        } else if (PdfToolbarProperties.DOWNLOAD_MENU_BUTTON_DELEGATE == key) {
            ListMenuButton downloadButton = view.findViewById(R.id.download_button);
            downloadButton.tryToFitLargestItem(true);
            downloadButton.setDelegate(
                    model.get(PdfToolbarProperties.DOWNLOAD_MENU_BUTTON_DELEGATE),
                    /* overrideOnClickListener= */ false);
        }
    }

    private static void updateTitleTooltip(TextView title) {
        CharSequence text = title.getText();
        if (text == null || TextUtils.isEmpty(text.toString().trim())) {
            title.setTooltipText(null);
            return;
        }
        Layout layout = title.getLayout();
        boolean isEllipsized =
                layout != null
                        && layout.getLineCount() > 0
                        && layout.getEllipsisCount(layout.getLineCount() - 1) > 0;
        title.setTooltipText(isEllipsized ? text : null);
    }

    private static String formatZoomPercentage(PropertyModel model) {
        return String.format(
                Locale.ENGLISH, "%.0f%%", model.get(PdfToolbarProperties.ZOOM_LEVEL) * 100);
    }

    private static void bindSubmitActions(EditText editText) {
        editText.setOnEditorActionListener(
                (v, actionId, event) -> {
                    if (isSubmitEditorAction(actionId, event)) {
                        editText.clearFocus();
                        return true;
                    }
                    return false;
                });
        // On Android 10 (API 29), TextView.doKeyDown does not dispatch KEYCODE_NUMPAD_ENTER to
        // OnEditorActionListener, so also listen for Enter key events directly.
        editText.setOnKeyListener(
                (v, keyCode, event) -> {
                    if (KeyNavigationUtil.isActionDown(event) && KeyNavigationUtil.isEnter(event)) {
                        editText.clearFocus();
                        return true;
                    }
                    return false;
                });
    }

    private static boolean isSubmitEditorAction(int actionId, @Nullable KeyEvent event) {
        return actionId == EditorInfo.IME_ACTION_GO
                || actionId == EditorInfo.IME_ACTION_DONE
                // Physical keyboard enter key returns IME_NULL.
                || (actionId == EditorInfo.IME_NULL
                        && event != null
                        && KeyNavigationUtil.isActionDown(event)
                        && KeyNavigationUtil.isEnter(event));
    }

    /** Returns the zoom percentage parsed from {@code text}, or -1 if it is not a valid integer. */
    private static int parseZoomPercentage(String text) {
        String trimmed = text.trim();
        if (trimmed.endsWith("%")) {
            trimmed = trimmed.substring(0, trimmed.length() - 1).trim();
        }
        try {
            return Integer.parseInt(trimmed);
        } catch (NumberFormatException e) {
            return -1;
        }
    }
}
