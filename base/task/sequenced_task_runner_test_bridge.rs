// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

chromium::import! {
    "//base:scoped_refptr";
    "//base:sequenced_task_runner";
}

#[cxx::bridge(namespace = "base::task::test")]
pub mod ffi {
    unsafe extern "C++" {
        include!("base/task/sequenced_task_runner_test_util.h");
        pub type TestRefCounted;

        /// # Safety
        /// `b` must be a valid pointer to a `bool` that outlives the returned
        /// `TestRefCounted` (which writes to it on destruction).
        pub unsafe fn CreateTestRefCounted(b: *mut bool) -> *mut TestRefCounted;
        pub fn HasOneRef(&self) -> bool;
        pub fn HasAtLeastOneRef(&self) -> bool;

        fn AddRef(&self);

        /// # Safety
        /// Same requirements as in base::memory::scoped_refptr::CxxRefCounted.
        unsafe fn Release(&self);
    }
}

// SAFETY:
// The C++ implementation guarantees that ref-counting is the only mechanism
// managing the lifetime of a `SequencedTaskRunner`.
unsafe impl scoped_refptr::CxxRefCounted for ffi::TestRefCounted {
    fn add_ref(&self) {
        self.AddRef();
    }

    // SAFETY: The trait imposes the same requirements as `Release`.
    unsafe fn release(&self) {
        // SAFETY: Same requirements as the function
        unsafe {
            self.Release();
        }
    }
}
