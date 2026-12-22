// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.autofill;

import android.os.Build;
import android.util.SparseArray;
import android.view.View;
import android.view.autofill.VirtualViewFillInfo;

import androidx.annotation.RequiresApi;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.LinkedHashSet;
import java.util.Locale;
import java.util.Set;

/**
 * This class is used to extract the VirtualViewFillInfo data required by {@link
 * android.view.autofill.AutofillManager#notifyVirtualViewsReady(View, SparseArray)} from the {@link
 * FormData} object sent for the cache request.
 */
@NullMarked
class PrefillRequest {
    public static final String TAG = "PrefillRequest";
    private static final String NO_SERVER_DATA = "NO_SERVER_DATA";
    private static final String UNKNOWN_FIELD_TYPE = "UNKNOWN_TYPE";
    private static final String EMPTY_FIELD_TYPE = "EMPTY_TYPE";
    private static final String PASSWORD_CONTROL_TYPE = "password";
    private final FormData mForm;

    public PrefillRequest(FormData form) {
        mForm = form;
    }

    public FormData getForm() {
        return mForm;
    }

    /**
     * Parses the form currently owned by this request into prefill hints that the Autofill
     * framework can use.
     *
     * @return a SparseArray of VirtualViewFillInfo keyed by virtual field id.
     */
    @RequiresApi(Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public SparseArray<VirtualViewFillInfo> getPrefillHints() {
        SparseArray<VirtualViewFillInfo> virtualViewsInfo;

        // Check the comment on SparseArrayWithWorkaround class.
        if (Build.VERSION.SDK_INT == Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            virtualViewsInfo = new SparseArrayWithWorkaround();
        } else {
            virtualViewsInfo = new SparseArray<>();
        }

        for (short i = 0; i < mForm.mFields.size(); ++i) {
            int virtualFieldId = FormData.toFieldVirtualId(mForm.mSessionId, i);
            String[] hints = getFieldHints(mForm.mFields.get(i));
            virtualViewsInfo.append(
                    virtualFieldId,
                    new VirtualViewFillInfo.Builder().setAutofillHints(hints).build());
        }

        return virtualViewsInfo;
    }

    private static String[] getFieldHints(FormFieldData field) {
        Set<String> hints = new LinkedHashSet<>();
        // Lowercase with Locale.ROOT because early Android U matches hints case-sensitively.
        String[] serverPredictions = field.getServerPredictions();
        if (serverPredictions != null) {
            for (String prediction : serverPredictions) {
                if (isUsableFieldType(prediction)) {
                    hints.add(prediction.toLowerCase(Locale.ROOT));
                }
            }
        }
        if (hints.isEmpty()) {
            if (isUsableFieldType(field.mHeuristicType)) {
                hints.add(field.mHeuristicType.toLowerCase(Locale.ROOT));
            }
            if (field.mAutocompleteAttr != null) {
                String trimmedAutocomplete = field.mAutocompleteAttr.trim();
                if (!trimmedAutocomplete.isEmpty()) {
                    for (String token : trimmedAutocomplete.split("\\s+")) {
                        hints.add(token.toLowerCase(Locale.ROOT));
                    }
                }
            }
            if (PASSWORD_CONTROL_TYPE.equals(field.mType)) {
                hints.add(PASSWORD_CONTROL_TYPE);
            }
        }
        return hints.toArray(new String[0]);
    }

    private static boolean isUsableFieldType(@Nullable String fieldType) {
        return fieldType != null
                && !fieldType.isEmpty()
                && !NO_SERVER_DATA.equals(fieldType)
                && !UNKNOWN_FIELD_TYPE.equals(fieldType)
                && !EMPTY_FIELD_TYPE.equals(fieldType);
    }
}
