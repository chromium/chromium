#[cfg(feature = "jvm-callback-support")]
use alloc::boxed::Box;
use core::ffi::c_void;
#[cfg(feature = "jvm-callback-support")]
use jni::{
    errors::{Result, ThrowRuntimeExAndDefault},
    objects::{Global, JObject},
    sys::jlong,
    EnvUnowned,
};

/// Struct representing a callback from Rust into a foreign language
///
/// This is largely used internally by the Diplomat macro, and should not need to be constructed
/// manually outside of that context
#[repr(C)]
pub struct Callback<ReturnType> {
    /// Any data required to run the callback; e.g. a pointer to the
    /// callback wrapper object in the foreign runtime + the runtime itself
    ///
    /// Note: Mutating this field directly in Rust is unsound, and this field will become
    /// private in `diplomat-runtime` 1.0 ([#1239](https://github.com/rust-diplomat/diplomat/issues/1239)).
    /// Prefer calling [`Callback::data()`].
    pub data: *mut c_void,
    /// Function to actually run the callback. Note the first param is mutable, but depending
    /// on if this is passed to a Fn or FnMut may not actually need to be.
    /// FFI-Callers of said functions should cast to mutable.
    ///
    /// Takes in `self.data` and any number of additional arguments.
    ///
    /// Note: Mutating this field directly in Rust is unsound, and this field will become
    /// private in `diplomat-runtime` 1.0 ([#1239](https://github.com/rust-diplomat/diplomat/issues/1239)).
    /// Prefer calling [`Callback::run_callback()`].
    pub run_callback: unsafe extern "C" fn(*mut c_void, ...) -> ReturnType,
    /// Function to destroy this callback struct.
    ///
    /// Takes in `self.data`
    ///
    /// Note: Mutating this field directly in Rust is unsound, and this field will become
    /// private in `diplomat-runtime` 1.0 ([#1239](https://github.com/rust-diplomat/diplomat/issues/1239)).
    /// Use [`Callback::new()`] to construct a [`Callback`] in Rust.
    pub destructor: Option<unsafe extern "C" fn(*mut c_void)>,
}

impl<ReturnType> Callback<ReturnType> {
    /// Constructs a [`Callback`] from raw FFI parts.
    ///
    /// # Safety
    ///
    /// - If `destructor` is `Some(f)`, calling `f(data)` once when this [`Callback`] is
    ///   dropped must be sound (in particular, `data` must remain valid until drop and must
    ///   not be freed elsewhere).
    /// - `run_callback` must be valid to invoke with `data` and the arguments expected by the
    ///   receiving Diplomat FFI function for as long as this [`Callback`] is alive.
    #[inline]
    pub const unsafe fn new(
        data: *mut c_void,
        run_callback: unsafe extern "C" fn(*mut c_void, ...) -> ReturnType,
        destructor: Option<unsafe extern "C" fn(*mut c_void)>,
    ) -> Self {
        Self {
            data,
            run_callback,
            destructor,
        }
    }

    /// Returns the opaque data pointer passed to the callback.
    #[inline]
    pub const fn data(&self) -> *mut c_void {
        self.data
    }

    /// Returns the C function pointer used to invoke the callback.
    #[inline]
    pub const fn run_callback(&self) -> unsafe extern "C" fn(*mut c_void, ...) -> ReturnType {
        self.run_callback
    }
}

impl<ReturnType> Drop for Callback<ReturnType> {
    fn drop(&mut self) {
        if let Some(destructor) = self.destructor {
            unsafe {
                (destructor)(self.data);
            }
        }
    }
}

// return a pointer to a JNI Global, which is a JVM GC root to the object provided.
// this can then be stored as a field in a struct, so that the struct
// is not deallocated until the JVM calls a destructor that unwraps
// the Global so it can be dropped.
#[cfg(feature = "jvm-callback-support")]
#[no_mangle]
extern "system" fn create_rust_jvm_cookie<'local>(
    mut env: EnvUnowned<'local>,
    obj_to_ref: JObject<'local>,
) -> jlong {
    env.with_env(|env| -> Result<jlong> {
        let global_ref = env.new_global_ref(obj_to_ref).unwrap();
        Ok(Box::into_raw(Box::new(global_ref)) as jlong)
    })
    .resolve::<ThrowRuntimeExAndDefault>()
}

#[cfg(feature = "jvm-callback-support")]
#[no_mangle]
extern "system" fn destroy_rust_jvm_cookie(global_ref_boxed: jlong) {
    unsafe {
        drop(Box::from_raw(global_ref_boxed as *mut Global<JObject>));
    }
}

#[cfg(test)]
mod tests {
    use core::cell::Cell;

    use super::*;

    unsafe extern "C" fn dummy_callback(_data: *mut c_void) -> i32 {
        0
    }

    unsafe extern "C" fn count_drop(data: *mut c_void) {
        // SAFETY: Test passes a live `&Cell<usize>` as `data` that outlives the `Callback`.
        let count = unsafe { &*data.cast::<Cell<usize>>() };
        count.set(count.get() + 1);
    }

    #[test]
    fn callback_getters() {
        let drops: Cell<usize> = Cell::new(0);
        let data_ptr = (&raw const drops).cast::<c_void>().cast_mut();
        // SAFETY: Test-only function pointer cast; `run_callback` is never invoked.
        let run_callback = unsafe {
            core::mem::transmute::<
                unsafe extern "C" fn(*mut c_void) -> i32,
                unsafe extern "C" fn(*mut c_void, ...) -> i32,
            >(dummy_callback)
        };
        // SAFETY: `drops` outlives `cb`, and `count_drop` only reads the `Cell` via shared ref.
        let cb = unsafe { Callback::new(data_ptr, run_callback, Some(count_drop)) };
        assert_eq!(cb.data(), data_ptr);
        assert!(core::ptr::fn_addr_eq(cb.run_callback(), run_callback));
        assert_eq!(drops.get(), 0);
        drop(cb);
        assert_eq!(drops.get(), 1);
    }
}
