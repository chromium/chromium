// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.autofill;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.graphics.RectF;
import android.view.View;
import android.view.ViewStructure;
import android.view.autofill.AutofillValue;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.List;

/**
 * The wrapper class of the native autofill::FormDataAndroid.
 *
 * <p>{@link #fillViewStructure(ViewStructure)} is used by other classes (i.e {@link
 * AutofillRequest} to translate the FormData object into a ViewStructure.
 */
@JNINamespace("autofill")
@NullMarked
public class FormData {
    public final int mSessionId;
    public final String mName;
    public final String mHost;
    public final List<FormFieldData> mFields;

    @VisibleForTesting
    @CalledByNative
    static FormData createFormData(
            int sessionId,
            @JniType("std::u16string") String name,
            @JniType("std::string") String origin,
            @JniType("std::vector") List<FormFieldData> fields) {
        return new FormData(sessionId, name, origin, fields);
    }

    public FormData(int sessionId, String name, String host, List<FormFieldData> fields) {
        mSessionId = sessionId;
        mName = name;
        mHost = host;
        mFields = fields;
    }

    /**
     * Translates the current form into a ViewStructure processed by Android's Autofill framework.
     *
     * @param structure out parameter, the structure passed to the framework.
     * @param focusFieldIndex the index of the field that is currently focused. -1 if unknown.
     */
    public void fillViewStructure(ViewStructure structure, short focusFieldIndex) {
        structure.setWebDomain(mHost);
        structure.setHtmlInfo(
                structure.newHtmlInfoBuilder("form").addAttribute("name", mName).build());
        int index = structure.addChildCount(mFields.size());
        short fieldIndex = 0;
        for (FormFieldData field : mFields) {
            ViewStructure child = structure.newChild(index++);
            if (focusFieldIndex == fieldIndex) {
                child.setFocused(true);
            }
            int virtualId = toFieldVirtualId(mSessionId, fieldIndex++);
            child.setAutofillId(assumeNonNull(structure.getAutofillId()), virtualId);
            field.setAutofillId(assumeNonNull(child.getAutofillId()));
            if (field.mAutocompleteAttr != null && !field.mAutocompleteAttr.isEmpty()) {
                child.setAutofillHints(field.mAutocompleteAttr.split(" +"));
            }
            child.setHint(field.mPlaceholder);
            child.setWebDomain(field.mOrigin);

            RectF bounds = field.getBoundsInContainerViewCoordinates();
            // Field has no scroll.
            child.setDimens(
                    (int) bounds.left,
                    (int) bounds.top,
                    /* scrollX= */ 0,
                    /* scrollY= */ 0,
                    (int) bounds.width(),
                    (int) bounds.height());
            child.setVisibility(field.getFocusable() ? View.VISIBLE : View.INVISIBLE);

            ViewStructure.HtmlInfo.Builder builder =
                    child.newHtmlInfoBuilder("input")
                            .addAttribute("name", field.mName == null ? "" : field.mName)
                            .addAttribute("type", field.mType == null ? "" : field.mType)
                            .addAttribute("label", field.mLabel == null ? "" : field.mLabel)
                            .addAttribute(
                                    "ua-autofill-hints",
                                    field.mHeuristicType == null ? "" : field.mHeuristicType)
                            .addAttribute("id", field.mId == null ? "" : field.mId)
                            .addAttribute(
                                    "crowdsourcing-autofill-hints",
                                    field.getServerType() == null ? "" : field.getServerType())
                            .addAttribute(
                                    "computed-autofill-hints",
                                    field.getOverallType() == null ? "" : field.getOverallType());
            if (AndroidAutofillFeatures.ANDROID_AUTOFILL_IMPROVED_VISIBILITY_DETECTION
                    .isEnabled()) {
                builder.addAttribute("visibility", field.getVisible() ? "visible" : "invisible");
            }
            // Compose multiple predictions to a string separated by ','.
            String[] predictions = field.getServerPredictions();
            if (predictions != null && predictions.length > 0) {
                builder.addAttribute(
                        "crowdsourcing-predictions-autofill-hints", String.join(",", predictions));
            }
            switch (field.getControlType()) {
                case FormFieldData.ControlType.LIST:
                    boolean includeOptionValues = shouldIncludeSelectOptionValues(field);
                    child.setAutofillType(View.AUTOFILL_TYPE_LIST);
                    child.setAutofillOptions(
                            getSelectAutofillOptions(field.mOptions, includeOptionValues));
                    int i = findOptionIndex(field.mOptions, field.getValue());
                    if (i != -1) {
                        child.setAutofillValue(AutofillValue.forList(i));
                    }
                    break;
                case FormFieldData.ControlType.TOGGLE:
                    break;
                case FormFieldData.ControlType.TEXT:
                case FormFieldData.ControlType.DATALIST:
                    child.setAutofillType(View.AUTOFILL_TYPE_TEXT);
                    child.setAutofillValue(AutofillValue.forText(field.getValue()));
                    if (field.mMaxLength != 0) {
                        builder.addAttribute("maxlength", String.valueOf(field.mMaxLength));
                    }
                    if (field.getControlType() == FormFieldData.ControlType.DATALIST) {
                        child.setAutofillOptions(
                                getDatalistAutofillOptions(field.mDatalistOptions));
                    }
                    break;
                default:
                    break;
            }
            child.setHtmlInfo(builder.build());
        }
    }

    static int toFieldVirtualId(int sessionId, short index) {
        return (sessionId << 16) | index;
    }

    static boolean shouldIncludeSelectOptionValues(FormFieldData field) {
        return field.isStateOrCountryField()
                && hasDistinctNonNumericOptionValues(field.mOptions)
                && AndroidAutofillFeatures.ANDROID_AUTOFILL_INCLUDE_ADDRESS_SELECT_OPTION_VALUES
                        .isEnabled();
    }

    private static boolean hasDistinctNonNumericOptionValues(List<SelectOption> selectOptions) {
        for (SelectOption option : selectOptions) {
            String value = option.getValue();
            if (!value.isEmpty() && !value.equals(option.getText()) && !isAsciiDigitsOnly(value)) {
                return true;
            }
        }
        return false;
    }

    private static boolean isAsciiDigitsOnly(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return false;
        }
        return true;
    }

    // ViewStructure.setAutofillOptions(CharSequence[]) only accepts a flat array of strings and
    // AutofillValue.forList(int) returns an index into that array, so option texts and non-numeric
    // option values are concatenated into a single array of length 2N.
    private static String[] getSelectAutofillOptions(
            List<SelectOption> selectOptions, boolean includeSelectOptionValues) {
        int numOptions = selectOptions.size();
        String[] options = new String[includeSelectOptionValues ? numOptions * 2 : numOptions];
        for (int i = 0; i < numOptions; i++) {
            SelectOption option = selectOptions.get(i);
            options[i] = option.getText();
            if (includeSelectOptionValues) {
                String value = option.getValue();
                options[numOptions + i] = isAsciiDigitsOnly(value) ? "" : value;
            }
        }
        return options;
    }

    private static String[] getDatalistAutofillOptions(List<SelectOption> datalistOptions) {
        String[] options = new String[datalistOptions.size()];
        for (int i = 0; i < datalistOptions.size(); i++) {
            options[i] = datalistOptions.get(i).getValue();
        }
        return options;
    }

    static int findOptionIndex(List<SelectOption> options, @Nullable String value) {
        if (value != null) {
            for (int i = 0; i < options.size(); i++) {
                if (value.equals(options.get(i).getValue())) return i;
            }
        }
        return -1;
    }
}
