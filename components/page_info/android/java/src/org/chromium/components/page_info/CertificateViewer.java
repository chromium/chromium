// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.page_info;

import android.app.Dialog;
import android.content.Context;
import android.graphics.Typeface;
import android.net.http.SslCertificate;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.AdapterView;
import android.widget.AdapterView.OnItemSelectedListener;
import android.widget.ArrayAdapter;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;

import androidx.appcompat.widget.AppCompatTextView;

import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.JavaUtils;
import org.chromium.base.Log;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.io.ByteArrayInputStream;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.security.cert.Certificate;
import java.security.cert.CertificateException;
import java.security.cert.CertificateFactory;
import java.security.cert.CertificateParsingException;
import java.security.cert.X509Certificate;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.Collection;
import java.util.List;

/** UI component for displaying certificate information. */
@NullMarked
public class CertificateViewer implements OnItemSelectedListener {
    private static final String X_509 = "X.509";
    private static final int SUBJECTALTERNATIVENAME_DNSNAME_ID = 2;
    private static final int SUBJECTALTERNATIVENAME_IPADDRESS_ID = 7;

    private final Context mContext;
    private final int mPadding;
    private ArrayList<LinearLayout> mViews;
    private @Nullable CertificateFactory mCertificateFactory;
    private @Nullable Dialog mDialog;

    public CertificateViewer(Context context) {
        mContext = context;
        mPadding =
                (int) context.getResources().getDimension(R.dimen.page_info_popup_padding_vertical);
    }

    /**
     * Show a dialog with the provided certificate information. Dialog will contain spinner allowing
     * the user to select which certificate to display.
     *
     * @param derData DER-encoded data representing a X509 certificate chain.
     */
    @Initializer
    public void showCertificateChain(byte[][] derData) {
        if (mDialog != null && mDialog.isShowing()) {
            assert mViews != null;
            return;
        }

        ArrayList<String> titles = new ArrayList<String>();
        mViews = new ArrayList<LinearLayout>();
        for (byte[] curDerData : derData) {
            addCertificate(curDerData, titles);
        }

        ArrayAdapter<String> arrayAdapter =
                new ArrayAdapter<String>(mContext, android.R.layout.simple_spinner_item, titles) {
                    @Override
                    public View getView(
                            int position, @Nullable View convertView, ViewGroup parent) {
                        TextView view = (TextView) super.getView(position, convertView, parent);
                        // Add extra padding on the end side to avoid overlapping the dropdown
                        // arrow.
                        view.setPaddingRelative(mPadding, mPadding, mPadding * 2, mPadding);
                        return view;
                    }
                };
        arrayAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);

        LinearLayout dialogContainer = new LinearLayout(mContext);
        dialogContainer.setOrientation(LinearLayout.VERTICAL);

        TextView title = new AppCompatTextView(mContext);
        title.setText(R.string.certtitle);
        title.setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);
        title.setTextAppearance(android.R.style.TextAppearance_Large);
        title.setTypeface(title.getTypeface(), Typeface.BOLD);
        title.setPadding(mPadding, mPadding, mPadding, mPadding / 2);
        dialogContainer.addView(title);

        Spinner spinner = new Spinner(mContext);
        spinner.setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);
        spinner.setAdapter(arrayAdapter);
        spinner.setOnItemSelectedListener(this);
        spinner.setDropDownWidth(ViewGroup.LayoutParams.MATCH_PARENT);
        // Remove padding so that dropdown has same width as the spinner.
        spinner.setPadding(0, 0, 0, 0);
        dialogContainer.addView(spinner);

        LinearLayout certContainer = new LinearLayout(mContext);
        certContainer.setOrientation(LinearLayout.VERTICAL);
        for (int i = 0; i < mViews.size(); ++i) {
            LinearLayout certificateView = mViews.get(i);
            if (i != 0) {
                certificateView.setVisibility(LinearLayout.GONE);
            }
            certContainer.addView(certificateView);
        }
        ScrollView scrollView = new ScrollView(mContext);
        scrollView.addView(certContainer);
        dialogContainer.addView(scrollView);

        mDialog = new Dialog(mContext);
        mDialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        mDialog.addContentView(
                dialogContainer,
                new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT,
                        LinearLayout.LayoutParams.MATCH_PARENT));
        mDialog.show();
    }

    /** Dismisses the certificate viewer dialog if it is currently showing. */
    public void dismiss() {
        if (mDialog != null && mDialog.isShowing()) {
            mDialog.dismiss();
        }
        mDialog = null;
    }

    public @Nullable Dialog getDialogForTesting() {
        return mDialog;
    }

    private void addCertificate(byte[] derData, List<String> titles) {
        try {
            if (mCertificateFactory == null) {
                mCertificateFactory = CertificateFactory.getInstance(X_509);
            }
            Certificate cert =
                    mCertificateFactory.generateCertificate(new ByteArrayInputStream(derData));
            addCertificateDetails(cert, getDigest(derData, "SHA-256"), titles);
        } catch (CertificateException e) {
            Log.e("CertViewer", "Error parsing certificate", e);
        }
    }

    private void addCertificateDetails(Certificate cert, byte[] sha256Digest, List<String> titles) {
        LinearLayout certificateView = new LinearLayout(mContext);
        mViews.add(certificateView);
        certificateView.setOrientation(LinearLayout.VERTICAL);

        X509Certificate x509 = (X509Certificate) cert;
        SslCertificate sslCert = new SslCertificate(x509);

        titles.add(sslCert.getIssuedTo().getCName());

        addSectionTitle(certificateView, CertificateViewerJni.get().getCertIssuedToText());
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertInfoCommonNameText(),
                sslCert.getIssuedTo().getCName());
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertInfoOrganizationText(),
                sslCert.getIssuedTo().getOName());
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertInfoOrganizationUnitText(),
                sslCert.getIssuedTo().getUName());
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertInfoSerialNumberText(),
                formatBytes(x509.getSerialNumber().toByteArray(), ':'));

        addSectionTitle(certificateView, CertificateViewerJni.get().getCertIssuedByText());
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertInfoCommonNameText(),
                sslCert.getIssuedBy().getCName());
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertInfoOrganizationText(),
                sslCert.getIssuedBy().getOName());
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertInfoOrganizationUnitText(),
                sslCert.getIssuedBy().getUName());

        addSectionTitle(certificateView, CertificateViewerJni.get().getCertValidityText());
        DateFormat dateFormat = DateFormat.getDateInstance(DateFormat.MEDIUM);
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertIssuedOnText(),
                dateFormat.format(sslCert.getValidNotBeforeDate()));
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertExpiresOnText(),
                dateFormat.format(sslCert.getValidNotAfterDate()));

        addSectionTitle(certificateView, CertificateViewerJni.get().getCertFingerprintsText());
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertSHA256FingerprintText(),
                formatBytes(sha256Digest, ' '));
        addItem(
                certificateView,
                CertificateViewerJni.get().getCertSHA256SPKIFingerprintText(),
                formatBytes(getDigest(x509.getPublicKey().getEncoded(), "SHA-256"), ' '));

        List<String> subjectAltNames = getSubjectAlternativeNames(x509);
        if (!subjectAltNames.isEmpty()) {
            addSectionTitle(certificateView, CertificateViewerJni.get().getCertExtensionText());
            addLabel(certificateView, CertificateViewerJni.get().getCertSANText());
            for (String name : subjectAltNames) {
                addValue(certificateView, name);
            }
        }
    }

    private void addSectionTitle(LinearLayout certificateView, String label) {
        TextView title = addLabel(certificateView, label);
        title.setAllCaps(true);
    }

    private void addItem(LinearLayout certificateView, String label, String value) {
        if (value.isEmpty()) return;

        addLabel(certificateView, label);
        addValue(certificateView, value);
    }

    private TextView addLabel(LinearLayout certificateView, String label) {
        TextView t = new AppCompatTextView(mContext);
        t.setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);
        t.setPadding(mPadding, mPadding / 2, mPadding, 0);
        t.setText(label);
        t.setTextAppearance(R.style.TextAppearance_TextMediumThick_Primary);
        certificateView.addView(t);
        return t;
    }

    private void addValue(LinearLayout certificateView, String value) {
        TextView t = new AppCompatTextView(mContext);
        t.setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);
        t.setText(value);
        t.setPadding(mPadding, 0, mPadding, mPadding / 2);
        t.setTextAppearance(R.style.TextAppearance_TextMedium_Primary);
        certificateView.addView(t);
    }

    private static String formatBytes(byte[] bytes, char separator) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < bytes.length; i++) {
            sb.append(String.format("%02X", bytes[i]));
            if (i != bytes.length - 1) {
                sb.append(separator);
            }
        }
        return sb.toString();
    }

    private static byte[] getDigest(byte[] bytes, String algorithm) {
        try {
            MessageDigest md = MessageDigest.getInstance(algorithm);
            md.update(bytes);
            return md.digest();
        } catch (NoSuchAlgorithmException e) {
            throw JavaUtils.throwUnchecked(e);
        }
    }

    private static List<String> getSubjectAlternativeNames(X509Certificate x509) {
        List<String> result = new ArrayList<>();
        Collection<List<?>> subjectAltNameList = null;
        try {
            subjectAltNameList = x509.getSubjectAlternativeNames();
        } catch (CertificateParsingException e) {
            // Ignore exception.
        }
        if (subjectAltNameList != null && !subjectAltNameList.isEmpty()) {
            for (List<?> names : subjectAltNameList) {
                if (names == null
                        || names.size() != 2
                        || names.get(0) == null
                        || names.get(0).getClass() != Integer.class
                        || names.get(1) == null
                        || names.get(1).getClass() != String.class) {
                    continue;
                }
                int id = ((Integer) names.get(0)).intValue();
                if ((id == SUBJECTALTERNATIVENAME_DNSNAME_ID
                        || id == SUBJECTALTERNATIVENAME_IPADDRESS_ID)) {
                    result.add(names.get(1).toString());
                }
            }
        }
        return result;
    }

    @Override
    public void onItemSelected(AdapterView<?> parent, View view, int position, long id) {
        for (int i = 0; i < mViews.size(); ++i) {
            mViews.get(i).setVisibility(i == position ? LinearLayout.VISIBLE : LinearLayout.GONE);
        }
    }

    @Override
    public void onNothingSelected(AdapterView<?> parent) {}

    @NativeMethods
    interface Natives {
        @JniType("std::string")
        String getCertIssuedToText();

        @JniType("std::string")
        String getCertInfoCommonNameText();

        @JniType("std::string")
        String getCertInfoOrganizationText();

        @JniType("std::string")
        String getCertInfoSerialNumberText();

        @JniType("std::string")
        String getCertInfoOrganizationUnitText();

        @JniType("std::string")
        String getCertIssuedByText();

        @JniType("std::string")
        String getCertValidityText();

        @JniType("std::string")
        String getCertIssuedOnText();

        @JniType("std::string")
        String getCertExpiresOnText();

        @JniType("std::string")
        String getCertFingerprintsText();

        @JniType("std::string")
        String getCertSHA256FingerprintText();

        @JniType("std::string")
        String getCertSHA256SPKIFingerprintText();

        @JniType("std::string")
        String getCertExtensionText();

        @JniType("std::string")
        String getCertSANText();
    }
}
