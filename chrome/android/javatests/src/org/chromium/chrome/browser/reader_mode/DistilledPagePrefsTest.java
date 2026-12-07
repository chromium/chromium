// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import androidx.test.filters.SmallTest;

import com.google.common.util.concurrent.AtomicDouble;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.web_distiller.core.DistilledPagePrefs;
import org.chromium.components.web_distiller.core.WebDistillerService;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.web_distiller.mojom.FontFamily;
import org.chromium.web_distiller.mojom.Theme;

import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

/** Test class for {@link DistilledPagePrefs}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class DistilledPagePrefsTest {
    private DistilledPagePrefs mDistilledPagePrefs;

    private static final double EPSILON = 1e-5;

    private static final TimeUnit SEMAPHORE_TIMEOUT_UNIT = TimeUnit.SECONDS;
    private static final long SEMAPHORE_TIMEOUT_VALUE = 5;

    @BeforeClass
    public static void setUpClass() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
    }

    @Before
    public void setUp() {
        getDistilledPagePrefs();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mDistilledPagePrefs.setUserPrefTheme(Theme.LIGHT);
                    mDistilledPagePrefs.setFontFamily(FontFamily.SANS_SERIF);
                    mDistilledPagePrefs.setFontScaling(/* scaling= */ 1.0f);
                    mDistilledPagePrefs.setLinksEnabled(/* enabled= */ true);
                });
    }

    private void getDistilledPagePrefs() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // TODO (https://crbug.com/40680929):  Add incognito mode tests.
                    WebDistillerService webDistillerService =
                            ReaderModeServiceFactory.getForProfile(
                                    ProfileManager.getLastUsedRegularProfile());
                    mDistilledPagePrefs = webDistillerService.getDistilledPagePrefs();
                });
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testGetAndSetUserPrefTheme() {
        // Check the default theme.
        Assert.assertEquals(Theme.LIGHT, getTheme());
        // Check that theme can be correctly set.
        setUserPrefTheme(Theme.DARK);
        Assert.assertEquals(Theme.DARK, getTheme());
        setUserPrefTheme(Theme.LIGHT);
        Assert.assertEquals(Theme.LIGHT, getTheme());
        setUserPrefTheme(Theme.SEPIA);
        Assert.assertEquals(Theme.SEPIA, getTheme());
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testSingleObserverTheme() throws InterruptedException {
        TestingObserver testObserver = new TestingObserver();
        addObserver(testObserver);

        Assert.assertEquals(Theme.LIGHT, testObserver.getTheme());
        setUserPrefTheme(Theme.DARK);
        // Check that testObserver's theme has been updated,
        Assert.assertEquals(Theme.DARK, testObserver.getThemeAfterWaiting());
        removeObserver(testObserver);
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testMultipleObserversTheme() throws InterruptedException {
        TestingObserver testObserverOne = new TestingObserver();
        addObserver(testObserverOne);
        TestingObserver testObserverTwo = new TestingObserver();
        addObserver(testObserverTwo);

        setUserPrefTheme(Theme.SEPIA);
        Assert.assertEquals(Theme.SEPIA, testObserverOne.getThemeAfterWaiting());
        Assert.assertEquals(Theme.SEPIA, testObserverTwo.getThemeAfterWaiting());
        removeObserver(testObserverOne);

        setUserPrefTheme(Theme.DARK);
        // Check that testObserverOne's theme is not changed but testObserverTwo's is.
        Assert.assertEquals(Theme.DARK, testObserverTwo.getThemeAfterWaiting());
        // There is no simple way to safely wait for something not to happen unless we force a timed
        // wait, which would slow down test runs. Since testObserverTwo has been invoked, we
        // incorrectly assume that testObserverOne would have been as well to keep the test runtime
        // short.
        Assert.assertEquals(Theme.SEPIA, testObserverOne.getTheme());
        removeObserver(testObserverTwo);
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testGetAndSetFontFamily() {
        // Check the default font family.
        Assert.assertEquals(FontFamily.SANS_SERIF, getFontFamily());
        // Check that font family can be correctly set.
        setFontFamily(FontFamily.SERIF);
        Assert.assertEquals(FontFamily.SERIF, getFontFamily());
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testSingleObserverFontFamily() throws InterruptedException {
        TestingObserver testObserver = new TestingObserver();
        addObserver(testObserver);

        Assert.assertEquals(FontFamily.SANS_SERIF, testObserver.getFontFamily());
        setFontFamily(FontFamily.SERIF);
        // Check that testObserver's font family has been updated.
        Assert.assertEquals(FontFamily.SERIF, testObserver.getFontFamilyAfterWaiting());
        removeObserver(testObserver);
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testMultipleObserversFontFamily() throws InterruptedException {
        TestingObserver testObserverOne = new TestingObserver();
        addObserver(testObserverOne);
        TestingObserver testObserverTwo = new TestingObserver();
        addObserver(testObserverTwo);

        setFontFamily(FontFamily.MONOSPACE);
        Assert.assertEquals(FontFamily.MONOSPACE, testObserverOne.getFontFamilyAfterWaiting());
        Assert.assertEquals(FontFamily.MONOSPACE, testObserverTwo.getFontFamilyAfterWaiting());
        removeObserver(testObserverOne);

        setFontFamily(FontFamily.SERIF);
        // Check that testObserverOne's font family is not changed but testObserverTwo's is.
        Assert.assertEquals(FontFamily.SERIF, testObserverTwo.getFontFamilyAfterWaiting());
        // There is no simple way to safely wait for something not to happen unless we force a timed
        // wait, which would slow down test runs. Since testObserverTwo has been invoked, we
        // incorrectly assume that testObserverOne would have been as well to keep the test runtime
        // short.
        Assert.assertEquals(FontFamily.MONOSPACE, testObserverOne.getFontFamily());
        removeObserver(testObserverTwo);
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testGetAndSetFontScaling() {
        // Check the default font scaling.
        Assert.assertEquals(1.0, getFontScaling(), EPSILON);
        // Check that font scaling can be correctly set.
        setFontScaling(1.2f);
        Assert.assertEquals(1.2, getFontScaling(), EPSILON);
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testSingleObserverFontScaling() throws InterruptedException {
        TestingObserver testObserver = new TestingObserver();
        addObserver(testObserver);

        Assert.assertNotEquals(1.1, testObserver.getFontScaling(), EPSILON);
        setFontScaling(1.1f);
        // Check that testObserver's font scaling has been updated.
        Assert.assertEquals(1.1, testObserver.getFontScalingAfterWaiting(), EPSILON);
        removeObserver(testObserver);
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testMultipleObserversFontScaling() throws InterruptedException {
        TestingObserver testObserverOne = new TestingObserver();
        addObserver(testObserverOne);
        TestingObserver testObserverTwo = new TestingObserver();
        addObserver(testObserverTwo);

        setFontScaling(1.3f);
        Assert.assertEquals(1.3, testObserverOne.getFontScalingAfterWaiting(), EPSILON);
        Assert.assertEquals(1.3, testObserverTwo.getFontScalingAfterWaiting(), EPSILON);
        removeObserver(testObserverOne);

        setFontScaling(0.9f);
        // Check that testObserverOne's font scaling is not changed but testObserverTwo's is.
        Assert.assertEquals(0.9, testObserverTwo.getFontScalingAfterWaiting(), EPSILON);
        // There is no simple way to safely wait for something not to happen unless we force a timed
        // wait, which would slow down test runs. Since testObserverTwo has been invoked, we
        // incorrectly assume that testObserverOne would have been as well to keep the test runtime
        // short.
        Assert.assertEquals(1.3, testObserverOne.getFontScaling(), EPSILON);
        removeObserver(testObserverTwo);
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testRepeatedAddAndDeleteObserver() {
        TestingObserver test = new TestingObserver();

        // Should successfully add the observer the first time.
        Assert.assertTrue(addObserver(test));
        // Observer cannot be added again, should return false.
        Assert.assertFalse(addObserver(test));

        // Delete the observer the first time.
        Assert.assertTrue(removeObserver(test));
        // Observer cannot be deleted again, should return false.
        Assert.assertFalse(removeObserver(test));
    }

    @Test
    @SmallTest
    @Feature({"ReaderMode"})
    public void testGetAndSetLinksEnabled() {
        // Check the default links enabled.
        Assert.assertTrue(getLinksEnabled());
        // Check that links enabled can be correctly set.
        setLinksEnabled(false);
        Assert.assertFalse(getLinksEnabled());
    }

    @Test
    @SmallTest
    @Feature({"DomDistiller"})
    public void testIncognitoPrefsIsolatedAndTornDown() throws InterruptedException {
        setUserPrefTheme(Theme.SEPIA);
        setFontFamily(FontFamily.SERIF);

        TestingObserver otrObserver = new TestingObserver();
        Profile otrProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Profile regularProfile = ProfileManager.getLastUsedRegularProfile();
                            OtrProfileId otrProfileId =
                                    OtrProfileId.createUnique("DistilledPagePrefsTest");
                            return regularProfile.getOrCreateOffTheRecordProfile(otrProfileId);
                        });

        DistilledPagePrefs otrPrefs = null;
        boolean otrDestroyed = false;
        try {
            otrPrefs =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                Profile regularProfile = ProfileManager.getLastUsedRegularProfile();
                                WebDistillerService regularService =
                                        ReaderModeServiceFactory.getForProfile(regularProfile);
                                WebDistillerService otrService =
                                        ReaderModeServiceFactory.getForProfile(otrProfile);
                                Assert.assertNotSame(regularService, otrService);
                                DistilledPagePrefs prefs = otrService.getDistilledPagePrefs();
                                Assert.assertNotSame(mDistilledPagePrefs, prefs);
                                return prefs;
                            });
            final DistilledPagePrefs finalOtrPrefs = otrPrefs;

            // OTR prefs inherit current values from the regular profile before diverging.
            Assert.assertEquals(
                    Theme.SEPIA,
                    (int) ThreadUtils.runOnUiThreadBlocking(() -> finalOtrPrefs.getTheme()));
            Assert.assertEquals(
                    FontFamily.SERIF,
                    (int) ThreadUtils.runOnUiThreadBlocking(() -> finalOtrPrefs.getFontFamily()));

            Assert.assertTrue(
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> finalOtrPrefs.addObserver(otrObserver)));

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        finalOtrPrefs.setUserPrefTheme(Theme.DARK);
                        finalOtrPrefs.setFontFamily(FontFamily.MONOSPACE);
                        finalOtrPrefs.setFontScaling(/* scaling= */ 1.5f);
                        finalOtrPrefs.setLinksEnabled(/* enabled= */ false);
                    });

            Assert.assertEquals(Theme.DARK, otrObserver.getThemeAfterWaiting());
            Assert.assertEquals(FontFamily.MONOSPACE, otrObserver.getFontFamilyAfterWaiting());
            Assert.assertEquals(1.5, otrObserver.getFontScalingAfterWaiting(), EPSILON);
            Assert.assertFalse(
                    ThreadUtils.runOnUiThreadBlocking(() -> finalOtrPrefs.getLinksEnabled()));

            // Regular profile prefs must remain untouched by OTR writes.
            Assert.assertEquals(Theme.SEPIA, getTheme());
            Assert.assertEquals(FontFamily.SERIF, getFontFamily());
            Assert.assertEquals(1.0, getFontScaling(), EPSILON);
            Assert.assertTrue(getLinksEnabled());

            // Destroying the OTR profile tears down its JNI wrappers and observer native peers,
            // and leaves late post-destroy calls safe no-ops.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> ProfileManager.destroyWhenAppropriate(otrProfile));
            otrDestroyed = true;

            Assert.assertFalse(
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> finalOtrPrefs.removeObserver(otrObserver)));
            ThreadUtils.runOnUiThreadBlocking(() -> finalOtrPrefs.setUserPrefTheme(Theme.LIGHT));
        } finally {
            if (!otrDestroyed) {
                final DistilledPagePrefs prefsToCleanUp = otrPrefs;
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            if (prefsToCleanUp != null) {
                                prefsToCleanUp.removeObserver(otrObserver);
                            }
                            ProfileManager.destroyWhenAppropriate(otrProfile);
                        });
            }
        }
    }

    private static class TestingObserver implements DistilledPagePrefs.Observer {
        private final AtomicInteger mFontFamily = new AtomicInteger();
        private final Semaphore mFontFamilySemaphore = new Semaphore(0);
        private final AtomicInteger mTheme = new AtomicInteger();
        private final Semaphore mThemeSemaphore = new Semaphore(0);
        private final AtomicDouble mFontScaling = new AtomicDouble();
        private final Semaphore mFontScalingSemaphore = new Semaphore(0);
        private final AtomicBoolean mLinksEnabled = new AtomicBoolean(true);

        public TestingObserver() {}

        public int getFontFamily() {
            return mFontFamily.get();
        }

        public int getFontFamilyAfterWaiting() throws InterruptedException {
            Assert.assertTrue(
                    "Did not receive an update for font family",
                    mFontFamilySemaphore.tryAcquire(
                            SEMAPHORE_TIMEOUT_VALUE, SEMAPHORE_TIMEOUT_UNIT));
            return getFontFamily();
        }

        @Override
        public void onChangeFontFamily(int font) {
            mFontFamily.set(font);
            mFontFamilySemaphore.release();
        }

        public int getTheme() {
            return mTheme.get();
        }

        public int getThemeAfterWaiting() throws InterruptedException {
            Assert.assertTrue(
                    "Did not receive an update for theme",
                    mThemeSemaphore.tryAcquire(SEMAPHORE_TIMEOUT_VALUE, SEMAPHORE_TIMEOUT_UNIT));
            return getTheme();
        }

        @Override
        public void onChangeTheme(int theme) {
            mTheme.set(theme);
            mThemeSemaphore.release();
        }

        public float getFontScaling() {
            return (float) mFontScaling.get();
        }

        public float getFontScalingAfterWaiting() throws InterruptedException {
            Assert.assertTrue(
                    "Did not receive an update for font scaling",
                    mFontScalingSemaphore.tryAcquire(
                            SEMAPHORE_TIMEOUT_VALUE, SEMAPHORE_TIMEOUT_UNIT));
            return getFontScaling();
        }

        @Override
        public void onChangeFontScaling(float scaling) {
            mFontScaling.set(scaling);
            mFontScalingSemaphore.release();
        }

        @Override
        public void onChangeLinksEnabled(boolean enabled) {
            mLinksEnabled.set(enabled);
        }
    }

    private int getFontFamily() {
        return ThreadUtils.runOnUiThreadBlocking(() -> mDistilledPagePrefs.getFontFamily());
    }

    private void setFontFamily(final int font) {
        ThreadUtils.runOnUiThreadBlocking(() -> mDistilledPagePrefs.setFontFamily(font));
    }

    private int getTheme() {
        return ThreadUtils.runOnUiThreadBlocking(() -> mDistilledPagePrefs.getTheme());
    }

    private void setUserPrefTheme(final int theme) {
        ThreadUtils.runOnUiThreadBlocking(() -> mDistilledPagePrefs.setUserPrefTheme(theme));
    }

    private float getFontScaling() {
        return ThreadUtils.runOnUiThreadBlocking(() -> mDistilledPagePrefs.getFontScaling());
    }

    private void setFontScaling(final float scaling) {
        ThreadUtils.runOnUiThreadBlocking(() -> mDistilledPagePrefs.setFontScaling(scaling));
    }

    private boolean getLinksEnabled() {
        return ThreadUtils.runOnUiThreadBlocking(() -> mDistilledPagePrefs.getLinksEnabled());
    }

    private void setLinksEnabled(final boolean enabled) {
        ThreadUtils.runOnUiThreadBlocking(() -> mDistilledPagePrefs.setLinksEnabled(enabled));
    }

    private boolean removeObserver(TestingObserver testObserver) {
        AtomicBoolean wasRemoved = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> wasRemoved.set(mDistilledPagePrefs.removeObserver(testObserver)));
        return wasRemoved.get();
    }

    private boolean addObserver(TestingObserver testObserver) {
        AtomicBoolean wasAdded = new AtomicBoolean();
        ThreadUtils.runOnUiThreadBlocking(
                () -> wasAdded.set(mDistilledPagePrefs.addObserver(testObserver)));
        return wasAdded.get();
    }
}
