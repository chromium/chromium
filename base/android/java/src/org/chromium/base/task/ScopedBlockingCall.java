// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.task;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Java counterpart of base::ScopedBlockingCall. Annotates a scope that may block (e.g. a
 * synchronous IPC or disk I/O), so that the native ThreadPool can compensate for the blocked worker
 * by scheduling additional workers. Without it, Java tasks that block on a ThreadPool worker keep
 * holding a slot in their thread group for the whole duration of the blocking call.
 *
 * <p>Must be used with try-with-resources so that scopes are closed on the same thread, in reverse
 * order of creation. Prefer "ignored" as the variable name. Example:
 *
 * <pre>
 *     try (ScopedBlockingCall ignored = ScopedBlockingCall.mayBlock()) {
 *         return doSomethingThatMayBlock();
 *     }
 * </pre>
 *
 * <p>See base/threading/scoped_blocking_call.h for the semantics of MAY_BLOCK and WILL_BLOCK.
 */
@NullMarked
@JNINamespace("base::android")
public final class ScopedBlockingCall implements AutoCloseable {
    @JniType("::base::ScopedBlockingCall")
    interface NativeScopedBlockingCall extends JniTypeToken {}

    // Native base::ScopedBlockingCall, or null if the native scheduler wasn't ready when this scope
    // was created (pre-native Java tasks don't run on the native ThreadPool).
    private final @Nullable JniUniquePtr<NativeScopedBlockingCall> mNativeScopedBlockingCall;

    private ScopedBlockingCall(boolean willBlock) {
        mNativeScopedBlockingCall =
                PostTask.isNativeSchedulerReady()
                        ? ScopedBlockingCallJni.get().create(willBlock)
                        : null;
    }

    /**
     * Annotates a scope that may block. If the scope lasts longer than the ThreadPool's MAY_BLOCK
     * threshold, the current worker is considered blocked and another worker may be scheduled.
     */
    public static ScopedBlockingCall mayBlock() {
        return new ScopedBlockingCall(/* willBlock= */ false);
    }

    /**
     * Annotates a scope that will block (e.g. a synchronous IPC). The current worker is considered
     * blocked immediately and another worker may be scheduled.
     */
    public static ScopedBlockingCall willBlock() {
        return new ScopedBlockingCall(/* willBlock= */ true);
    }

    @Override
    public void close() {
        if (mNativeScopedBlockingCall != null) {
            mNativeScopedBlockingCall.destroy();
        }
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeScopedBlockingCall> create(boolean willBlock);
    }
}
