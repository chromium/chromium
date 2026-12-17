// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.net;

import static org.chromium.net.test.util.CertTestUtil.CERTS_DIRECTORY;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.net.test.util.CertTestUtil;

import java.io.IOException;
import java.io.RandomAccessFile;
import java.security.GeneralSecurityException;
import java.security.KeyStore;
import java.security.cert.X509Certificate;
import java.util.Arrays;

import javax.net.ssl.TrustManager;
import javax.net.ssl.TrustManagerFactory;
import javax.net.ssl.X509TrustManager;

/** Tests for org.chromium.net.X509Util. */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class X509UtilTest {
    private static final String BAD_EKU_TEST_ROOT = "eku-test-root.pem";
    private static final String CRITICAL_CODE_SIGNING_EE = "crit-codeSigning-chain.pem";
    private static final String NON_CRITICAL_CODE_SIGNING_EE = "non-crit-codeSigning-chain.pem";
    private static final String WEB_CLIENT_AUTH_EE = "invalid_key_usage_cert.der";
    private static final String OK_CERT = "ok_cert.pem";
    private static final String GOOD_ROOT_CA = "root_ca_cert.pem";

    private static byte[] readFileBytes(String pathname) throws IOException {
        RandomAccessFile file = new RandomAccessFile(pathname, "r");
        byte[] bytes = new byte[(int) file.length()];
        int bytesRead = file.read(bytes);
        if (bytesRead != bytes.length) {
            return Arrays.copyOfRange(bytes, 0, bytesRead);
        }
        return bytes;
    }

    @After
    public void tearDown() {
        try {
            X509Util.clearTestRootCertificates();
        } catch (Exception e) {
            Assert.fail("Could not clear test root certificates: " + e.toString());
        }
    }

    @Test
    @MediumTest
    public void testEkusVerified() throws GeneralSecurityException, IOException {
        X509Util.addTestRootCertificate(CertTestUtil.pemToDer(CERTS_DIRECTORY + BAD_EKU_TEST_ROOT));
        X509Util.addTestRootCertificate(CertTestUtil.pemToDer(CERTS_DIRECTORY + GOOD_ROOT_CA));

        Assert.assertFalse(
                X509Util.verifyKeyUsage(
                        X509Util.createCertificateFromBytes(
                                CertTestUtil.pemToDer(
                                        CERTS_DIRECTORY + CRITICAL_CODE_SIGNING_EE))));

        Assert.assertFalse(
                X509Util.verifyKeyUsage(
                        X509Util.createCertificateFromBytes(
                                CertTestUtil.pemToDer(
                                        CERTS_DIRECTORY + NON_CRITICAL_CODE_SIGNING_EE))));

        Assert.assertFalse(
                X509Util.verifyKeyUsage(
                        X509Util.createCertificateFromBytes(
                                readFileBytes(CERTS_DIRECTORY + WEB_CLIENT_AUTH_EE))));

        Assert.assertTrue(
                X509Util.verifyKeyUsage(
                        X509Util.createCertificateFromBytes(
                                CertTestUtil.pemToDer(CERTS_DIRECTORY + OK_CERT))));
    }

    // Precomputed self-signed X.509v3 EC P-256 test MTC CA certificate (valid 2025-2099) with the
    // draft-ietf-plants-merkle-tree-certs-07 critical MTC CA extension (1.3.6.1.5.5.7.1.38, DER
    // NULL) and an id-rdna-trustAnchorID (1.3.6.1.5.5.7.25.3) Subject RDN for Trust Anchor ID
    // 32473.1 (0x81 0xfd 0x59 0x01).
    private static final int[] TEST_MTC_CA_DER = {
        0x30, 0x82, 0x01, 0x2C, 0x30, 0x81, 0xD4, 0xA0, 0x03, 0x02, 0x01, 0x02,
        0x02, 0x01, 0x01, 0x30, 0x0A, 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D,
        0x04, 0x03, 0x02, 0x30, 0x14, 0x31, 0x12, 0x30, 0x10, 0x06, 0x08, 0x2B,
        0x06, 0x01, 0x05, 0x05, 0x07, 0x19, 0x03, 0x0D, 0x04, 0x81, 0xFD, 0x59,
        0x01, 0x30, 0x20, 0x17, 0x0D, 0x32, 0x35, 0x30, 0x31, 0x30, 0x31, 0x30,
        0x30, 0x30, 0x30, 0x30, 0x30, 0x5A, 0x18, 0x0F, 0x32, 0x30, 0x39, 0x39,
        0x30, 0x31, 0x30, 0x31, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x5A, 0x30,
        0x14, 0x31, 0x12, 0x30, 0x10, 0x06, 0x08, 0x2B, 0x06, 0x01, 0x05, 0x05,
        0x07, 0x19, 0x03, 0x0D, 0x04, 0x81, 0xFD, 0x59, 0x01, 0x30, 0x59, 0x30,
        0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01, 0x06, 0x08,
        0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04,
        0x27, 0x96, 0xFA, 0xAB, 0x56, 0xAF, 0xBF, 0x55, 0x08, 0x7A, 0xF4, 0xE6,
        0xCE, 0xB0, 0x48, 0xB2, 0x5A, 0x7A, 0x44, 0x35, 0x1B, 0xF3, 0x85, 0x16,
        0xD9, 0x32, 0x38, 0xD3, 0x31, 0xED, 0xD8, 0xEC, 0x71, 0x0A, 0x27, 0x49,
        0xEA, 0xE8, 0xC9, 0x1C, 0x0A, 0x7D, 0xA4, 0x19, 0x8A, 0x36, 0x0E, 0xBA,
        0xF6, 0x65, 0x24, 0xDD, 0xEC, 0xEF, 0x86, 0x8F, 0xB2, 0xFF, 0x80, 0x5B,
        0x40, 0x22, 0xF6, 0xA1, 0xA3, 0x15, 0x30, 0x13, 0x30, 0x11, 0x06, 0x08,
        0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x01, 0x26, 0x01, 0x01, 0xFF, 0x04,
        0x02, 0x05, 0x00, 0x30, 0x0A, 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D,
        0x04, 0x03, 0x02, 0x03, 0x47, 0x00, 0x30, 0x44, 0x02, 0x20, 0x59, 0x4A,
        0xED, 0xAD, 0x8B, 0x40, 0xD4, 0xAB, 0xE7, 0x53, 0xEC, 0xB3, 0x36, 0x24,
        0xB3, 0x11, 0xEE, 0x55, 0xDC, 0xE1, 0x6B, 0xFB, 0x38, 0x55, 0x11, 0xCD,
        0x9D, 0x29, 0x18, 0xF2, 0xF9, 0x04, 0x02, 0x20, 0x5B, 0xFC, 0x89, 0x16,
        0x9C, 0x61, 0xE9, 0x17, 0x54, 0xD9, 0x18, 0x0E, 0x1B, 0x9A, 0x3D, 0x0D,
        0x36, 0x1E, 0xA9, 0x0D, 0xBC, 0x86, 0x9A, 0x55, 0xFE, 0x52, 0x3D, 0x16,
        0x8A, 0xA3, 0x98, 0x74,
    };

    private static X509TrustManager findX509TrustManager(TrustManagerFactory tmf) {
        for (TrustManager tm : tmf.getTrustManagers()) {
            if (tm instanceof X509TrustManager) {
                return (X509TrustManager) tm;
            }
        }
        throw new AssertionError("No X509TrustManager returned by " + tmf.getProvider().getName());
    }

    private static void assertValidTrustAnchorIdList(byte[] wire) {
        int offset = 0;
        while (offset < wire.length) {
            int entryLen = wire[offset] & 0xff;
            Assert.assertTrue(
                    "Trust Anchor ID entry at offset " + offset + " must be non-empty",
                    entryLen > 0);
            offset += 1 + entryLen;
            Assert.assertTrue(
                    "Truncated Trust Anchor ID entry ending at offset "
                            + offset
                            + " (length "
                            + wire.length
                            + ")",
                    offset <= wire.length);
        }
        Assert.assertEquals(wire.length, offset);
    }

    @Test
    @MediumTest
    @DisabledTest(
            message =
                    "https://crbug.com/546388945: Enable once android.net.ssl.TlsX509TrustManager"
                            + " ships on test devices.")
    public void testTrustManagersHelper_realPlatformApi() throws GeneralSecurityException {
        Assert.assertTrue(TrustManagersHelper.isAvailable());

        TrustManagerFactory tmf =
                TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());
        tmf.init((KeyStore) null);
        X509TrustManager defaultTm = findX509TrustManager(tmf);
        Assert.assertTrue(TrustManagersHelper.isSupportedTrustManager(defaultTm));

        X509TrustManager customTm =
                new X509TrustManager() {
                    @Override
                    public void checkClientTrusted(X509Certificate[] chain, String authType) {}

                    @Override
                    public void checkServerTrusted(X509Certificate[] chain, String authType) {}

                    @Override
                    public X509Certificate[] getAcceptedIssuers() {
                        return new X509Certificate[0];
                    }
                };
        Assert.assertFalse(TrustManagersHelper.isSupportedTrustManager(customTm));
        Assert.assertNull(TrustManagersHelper.getRequestedTrustAnchorIds(customTm, "example.com"));

        Assert.assertThrows(
                IllegalArgumentException.class,
                () -> TrustManagersHelper.getRequestedTrustAnchorIds(defaultTm, ".example.com"));

        byte[] ids = TrustManagersHelper.getRequestedTrustAnchorIds(defaultTm, "example.com");
        if (ids != null) {
            assertValidTrustAnchorIdList(ids);
        }
        Assert.assertNull(X509Util.getRequestedTrustAnchorIds(".example.com"));
    }

    @Test
    @MediumTest
    @DisabledTest(
            message =
                    "https://crbug.com/546388945: Enable once android.net.ssl.TlsX509TrustManager"
                            + " and merkle_tree_certificates are enabled on test devices.")
    public void testTrustManagersHelper_realPlatformApi_explicitMtcKeyStore()
            throws GeneralSecurityException, IOException {
        Assert.assertTrue(TrustManagersHelper.isAvailable());

        KeyStore keyStore = KeyStore.getInstance(KeyStore.getDefaultType());
        keyStore.load(null);
        // Trust Anchor ID 32473.1 (RELATIVE-OID contents octets) in length-prefixed wire form.
        byte[] expectedWire = new byte[] {0x04, (byte) 0x81, (byte) 0xfd, 0x59, 0x01};
        byte[] der = new byte[TEST_MTC_CA_DER.length];
        for (int i = 0; i < der.length; i++) {
            der[i] = (byte) TEST_MTC_CA_DER[i];
        }
        X509Certificate mtcCa = X509Util.createCertificateFromBytes(der);
        keyStore.setCertificateEntry("test-mtc-ca", mtcCa);

        TrustManagerFactory tmf =
                TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());
        tmf.init(keyStore);
        X509TrustManager trustManager = findX509TrustManager(tmf);
        Assert.assertTrue(TrustManagersHelper.isSupportedTrustManager(trustManager));
        Assert.assertArrayEquals(
                expectedWire,
                TrustManagersHelper.getRequestedTrustAnchorIds(trustManager, "example.com"));
    }
}
