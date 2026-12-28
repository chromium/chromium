// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chromecast.shell;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.when;

import android.app.Application;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;

/** Tests for {@link CastBrowserApplication}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class CastBrowserApplicationTest {
    @Test
    public void testGetBrowserPackageInfoPreservesLoadedApplicationInfo() throws Exception {
        Application app = spy((Application) ApplicationProvider.getApplicationContext());
        PackageManager pm = mock(PackageManager.class);
        doReturn(pm).when(app).getPackageManager();
        ContextUtils.initApplicationContextForTests(app);

        ApplicationInfo loadedAppInfo = new ApplicationInfo();
        loadedAppInfo.sourceDir = "/data/app/com.google.android.apps.mediashell/base.apk";
        loadedAppInfo.sharedLibraryFiles =
                new String[] {"/system/framework/com.android.libraries.tv.tvsystem.jar"};
        doReturn(loadedAppInfo).when(app).getApplicationInfo();

        // Simulate PackageManager.getPackageInfo(pkg, 0), which omits sharedLibraryFiles.
        PackageInfo pmPackageInfo = new PackageInfo();
        pmPackageInfo.packageName = app.getPackageName();
        pmPackageInfo.versionName = "3.74.525695";
        pmPackageInfo.applicationInfo = new ApplicationInfo();
        pmPackageInfo.applicationInfo.sourceDir = loadedAppInfo.sourceDir;
        pmPackageInfo.applicationInfo.sharedLibraryFiles = null;
        when(pm.getPackageInfo(app.getPackageName(), 0)).thenReturn(pmPackageInfo);

        PackageInfo result = CastBrowserApplication.getBrowserPackageInfo(app);

        assertNotNull(result);
        assertEquals("3.74.525695", result.versionName);
        assertSame(loadedAppInfo, result.applicationInfo);
        assertArrayEquals(
                new String[] {"/system/framework/com.android.libraries.tv.tvsystem.jar"},
                result.applicationInfo.sharedLibraryFiles);
    }

    @Test
    public void testGetBrowserPackageInfoReturnsNullWhenPackageNotFound() throws Exception {
        Application app = spy((Application) ApplicationProvider.getApplicationContext());
        PackageManager pm = mock(PackageManager.class);
        doReturn(pm).when(app).getPackageManager();
        ContextUtils.initApplicationContextForTests(app);
        when(pm.getPackageInfo(app.getPackageName(), 0))
                .thenThrow(new PackageManager.NameNotFoundException());

        assertNull(CastBrowserApplication.getBrowserPackageInfo(app));
    }

    @Test
    public void testGetBrowserPackageInfoKeepsPackageManagerAppInfoWhenLoadedAppInfoIsNull()
            throws Exception {
        Application app = spy((Application) ApplicationProvider.getApplicationContext());
        PackageManager pm = mock(PackageManager.class);
        doReturn(pm).when(app).getPackageManager();
        doReturn(null).when(app).getApplicationInfo();
        ContextUtils.initApplicationContextForTests(app);

        PackageInfo pmPackageInfo = new PackageInfo();
        pmPackageInfo.packageName = app.getPackageName();
        pmPackageInfo.versionName = "3.74.525695";
        pmPackageInfo.applicationInfo = new ApplicationInfo();
        when(pm.getPackageInfo(app.getPackageName(), 0)).thenReturn(pmPackageInfo);

        PackageInfo result = CastBrowserApplication.getBrowserPackageInfo(app);

        assertNotNull(result);
        assertSame(pmPackageInfo.applicationInfo, result.applicationInfo);
    }
}
