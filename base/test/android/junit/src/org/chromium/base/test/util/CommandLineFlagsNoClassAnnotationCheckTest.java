// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.util;

import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.CommandLine;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.test.BaseRobolectricTestRunner;

import java.lang.annotation.Annotation;
import java.util.List;

/**
 * Unit tests for {@link CommandLineFlags} annotations. This is for testing when there is no
 * annotation on the class level.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class CommandLineFlagsNoClassAnnotationCheckTest {
    @Test
    public void testNoAnnotation() throws Throwable {
        var switches = CommandLine.getInstance().getSwitches();
        Assert.assertTrue("CommandLine switches should be empty: " + switches, switches.isEmpty());
    }

    @Test
    @CommandLineFlags.Add("some-switch")
    public void testAddSwitch_method() throws Throwable {
        Assert.assertTrue(
                "some-switch should be appended",
                CommandLine.getInstance().hasSwitch("some-switch"));
    }

    @Test
    @CommandLineFlags.Add("some-switch=method_value")
    @CommandLineFlags.Remove("some-switch")
    public void testAddThenRemoveSwitch_method() throws Throwable {
        Assert.assertEquals(
                "some-switch should be removed from the class level and added back, not ignored",
                "method_value",
                CommandLine.getInstance().getSwitchValue("some-switch"));
    }

    @Test
    @CommandLineFlags.Remove("some-switch")
    @CommandLineFlags.Add("some-switch=method_value")
    public void testRemoveThenAddSwitch_method() throws Throwable {
        Assert.assertEquals(
                "some-switch should be removed from the class level and added back, not ignored",
                "method_value",
                CommandLine.getInstance().getSwitchValue("some-switch"));
    }

    @Test
    public void testDefaultFlags_appliedAndReset() {
        CommandLineFlags.reset(List.of("default-switch"), new Annotation[0], null);
        Assert.assertTrue(
                "default-switch should be appended",
                CommandLine.getInstance().hasSwitch("default-switch"));

        CommandLineFlags.reset(new Annotation[0], null);
        Assert.assertFalse(
                "default-switch should be removed on subsequent reset without it",
                CommandLine.getInstance().hasSwitch("default-switch"));
    }

    @Test
    @CommandLineFlags.Remove("default-switch")
    public void testDefaultFlags_removedByMethodAnnotation() throws Throwable {
        Annotation[] methodAnnotations =
                getClass().getMethod("testDefaultFlags_removedByMethodAnnotation").getAnnotations();
        CommandLineFlags.reset(List.of("default-switch"), new Annotation[0], methodAnnotations);
        Assert.assertFalse(
                "default-switch should be removed by @CommandLineFlags.Remove",
                CommandLine.getInstance().hasSwitch("default-switch"));
    }

    @Test
    public void testDefaultFlags_idempotentResetPreservesFeatureOverrides() {
        CommandLineFlags.reset(List.of("default-switch"), new Annotation[0], null);
        FeatureOverrides.enable("TestFeature");

        CommandLineFlags.reset(List.of("default-switch"), new Annotation[0], null);
        Assert.assertEquals(
                "Idempotent reset with valueless default switch should preserve FeatureOverrides",
                Boolean.TRUE,
                FeatureOverrides.getTestValueForFeatureStrict("TestFeature"));
    }
}
