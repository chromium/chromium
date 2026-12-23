// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.features;

import static org.mockito.Mockito.when;

import org.jni_zero.JniPtr;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.customtabs.features.TabInteractionRecorder.NativeTabInteractionRecorderAndroid;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit test for {@link TabInteractionRecorder} on the java side. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabInteractionRecorderUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock Tab mTab;
    @Mock Profile mProfile;

    private TestNativeInteractionRecorder mTestNative;
    private TabInteractionRecorder mTestRecorder;
    private PrefService mPrefs;

    @Before
    public void setup() {
        mTestNative = new TestNativeInteractionRecorder();
        TabInteractionRecorderJni.setInstanceForTesting(mTestNative);
        mPrefs = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefs);

        TabInteractionRecorder.createForTab(mTab);
        TabInteractionRecorder recorder = TabInteractionRecorder.getFromTab(mTab);
        Assert.assertNotNull("Recorder not created.", recorder);
    }

    @After
    public void tearDown() {
        if (mTestRecorder != null) {
            mTestRecorder.onNativeDestroyed();
        }
    }

    @Test
    public void hadFormInteractionOnTabClosing() {
        mTestNative.paramHadFormInteractionInSession = true;
        mTestNative.paramHadFormInteractionInActivePage = true;
        TabInteractionRecorder.getFromTab(mTab).onTabClosing(mProfile);

        Assert.assertTrue(
                "Pref <CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION> is not recorded.",
                mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
        Assert.assertTrue(
                "Value of pref <CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION> is wrong.",
                mPrefs.getBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
        Assert.assertTrue(
                "Pref <CUSTOM_TABS_LAST_CLOSE_TIMESTAMP> is not recorded.",
                mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP));
    }

    @Test
    public void hadNavigationInteractionOnTabClosing() {
        mTestNative.paramHadNavigationInteraction = true;
        TabInteractionRecorder.getFromTab(mTab).onTabClosing(mProfile);

        Assert.assertTrue(
                "Pref <CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION> is not recorded.",
                mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
        Assert.assertTrue(
                "Value of pref <CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION> is wrong.",
                mPrefs.getBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
        Assert.assertTrue(
                "Pref <CUSTOM_TABS_LAST_CLOSE_TIMESTAMP> is not recorded.",
                mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP));
    }

    @Test
    public void noInteractionOnTabClosing() {
        mTestNative.paramHadFormInteractionInSession = false;
        mTestNative.paramHadFormInteractionInActivePage = false;
        mTestNative.paramHadNavigationInteraction = false;
        TabInteractionRecorder.getFromTab(mTab).onTabClosing(mProfile);

        Assert.assertTrue(
                "Pref <CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION> is not recorded.",
                mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
        Assert.assertFalse(
                "Value of pref <CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION> is wrong.",
                mPrefs.getBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
        Assert.assertTrue(
                "Pref <CUSTOM_TABS_LAST_CLOSE_TIMESTAMP> is not recorded.",
                mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP));
    }

    @Test
    public void offTheRecordTabClosingIsNotRecorded() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        mTestNative.paramHadNavigationInteraction = true;
        TabInteractionRecorder.getFromTab(mTab).onTabClosing(mProfile);

        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP));
    }

    @Test
    public void resetTabInteractionRecords() {
        mPrefs.setLong(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP, 1L);
        mPrefs.setBoolean(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION, true);

        TabInteractionRecorder.resetTabInteractionRecords(mProfile);

        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TAB_INTERACTION));
        Assert.assertFalse(mPrefs.hasPrefPath(Pref.CUSTOM_TABS_LAST_CLOSE_TIMESTAMP));
    }

    class TestNativeInteractionRecorder implements TabInteractionRecorder.Natives {
        public boolean paramDidGetUserInteraction;
        public boolean paramHadFormInteractionInSession;
        public boolean paramHadFormInteractionInActivePage;
        public boolean paramHadNavigationInteraction;

        @Override
        public TabInteractionRecorder getFromTab(Tab tab) {
            return mTestRecorder;
        }

        @Override
        public TabInteractionRecorder createForTab(Tab tab) {
            mTestRecorder = new TabInteractionRecorder();
            return mTestRecorder;
        }

        @Override
        public boolean didGetUserInteraction(JniPtr<NativeTabInteractionRecorderAndroid> self) {
            return paramDidGetUserInteraction;
        }

        @Override
        public boolean hadFormInteractionInSession(
                JniPtr<NativeTabInteractionRecorderAndroid> self) {
            return paramHadFormInteractionInSession;
        }

        @Override
        public boolean hadFormInteractionInActivePage(
                JniPtr<NativeTabInteractionRecorderAndroid> self) {
            return paramHadFormInteractionInActivePage;
        }

        @Override
        public boolean hadNavigationInteraction(JniPtr<NativeTabInteractionRecorderAndroid> self) {
            return paramHadNavigationInteraction;
        }

        @Override
        public void reset(JniPtr<NativeTabInteractionRecorderAndroid> self) {
            paramHadFormInteractionInSession = false;
            paramHadFormInteractionInActivePage = false;
            paramHadNavigationInteraction = false;
            paramDidGetUserInteraction = false;
        }
    }
}
