//! A thin rust wrapper for Android system properties.
//!
//! This crate is similar to the `android-properties` crate with the exception that
//! the necessary Android libc symbols are loaded dynamically instead of linked
//! statically. In practice this means that the same binary will work with old and
//! new versions of Android, even though the API for reading system properties changed
//! around Android L.
//!
//! ## Example
//!
//! ```rust
//! use android_system_properties::AndroidSystemProperties;
//!
//! let properties = AndroidSystemProperties::new();
//!
//! if let Some(value) = properties.get("persist.sys.timezone") {
//!    println!("{}", value);
//! }
//! ```
//!
//! ## Listing and setting properties
//!
//! For the sake of simplicity this crate currently only contains what's needed by wgpu.
//! The implementations for listing and setting properties can be added back if anyone needs
//! them (let me know by filing an issue).
//!
//! ## License
//!
//! Licensed under either of
//!
//!  * Apache License, Version 2.0 ([LICENSE-APACHE] or <https://www.apache.org/licenses/LICENSE-2.0>)
//!  * MIT license ([LICENSE-MIT] or <https://opensource.org/license/mit>)
//!
//! at your option.
//!
//! [LICENSE-APACHE]: https://github.com/nical/android_system_properties/blob/804681c5c1c93d4fab29c1a2f47b7d808dc70fd3/LICENSE-APACHE
//! [LICENSE-MIT]: https://github.com/nical/android_system_properties/blob/804681c5c1c93d4fab29c1a2f47b7d808dc70fd3/LICENSE-MIT

use std::{
    ffi::{CStr, CString},
    os::raw::{c_char, c_int, c_void},
};

#[cfg(target_os = "android")]
use std::mem;

/// Invoked by `__system_property_read_callback` with the `payload` pointer that
/// was handed to it as the opaque cookie.
///
/// # Safety
///
/// `payload` must point to a live, initialized `Option<String>` and, when non-null,
/// `value` must point to a valid nul-terminated string.
///
/// Must not unwind: it is called from C. Empty values and values that are not valid
/// UTF-8 are reported as `None` rather than panicking.
unsafe extern "C" fn property_callback(
    payload: *mut Option<String>,
    _name: *const c_char,
    value: *const c_char,
    _serial: u32,
) {
    if value.is_null() {
        (*payload) = None;
        return;
    }
    let cvalue = CStr::from_ptr(value);
    (*payload) = cvalue
        .to_str()
        .ok()
        .filter(|s| !s.is_empty())
        .map(|s| s.to_string());
}

type Callback = unsafe extern "C" fn(*mut Option<String>, *const c_char, *const c_char, u32);

type SystemPropertyGetFn = unsafe extern "C" fn(*const c_char, *mut c_char) -> c_int;
type SystemPropertyFindFn = unsafe extern "C" fn(*const c_char) -> *const c_void;
type SystemPropertyReadCallbackFn = unsafe extern "C" fn(*const c_void, Callback, *mut Option<String>);

#[derive(Debug)]
/// An object that can retrieve android system properties.
///
/// ## Example
///
/// ```
/// use android_system_properties::AndroidSystemProperties;
///
/// let properties = AndroidSystemProperties::new();
///
/// if let Some(value) = properties.get("persist.sys.timezone") {
///    println!("{}", value);
/// }
/// ```
pub struct AndroidSystemProperties {
    libc_so: *mut c_void,
    get_fn: Option<SystemPropertyGetFn>,
    find_fn: Option<SystemPropertyFindFn>,
    read_callback_fn: Option<SystemPropertyReadCallbackFn>,
}

unsafe impl Send for AndroidSystemProperties {}
unsafe impl Sync for AndroidSystemProperties {}

impl AndroidSystemProperties {
    #[cfg(not(target_os = "android"))]
    /// Create an entry point for accessing Android properties.
    pub fn new() -> Self {
        AndroidSystemProperties {
            libc_so: std::ptr::null_mut(),
            find_fn: None,
            read_callback_fn: None,
            get_fn: None,
        }
    }

    #[cfg(target_os = "android")]
    /// Create an entry point for accessing Android properties.
    pub fn new() -> Self {
        let libc_so = unsafe { libc::dlopen(b"libc.so\0".as_ptr().cast(), libc::RTLD_NOLOAD) };

        let mut properties = AndroidSystemProperties {
            libc_so,
            find_fn: None,
            read_callback_fn: None,
            get_fn: None,
        };

        if libc_so.is_null() {
            return properties;
        }


        unsafe fn load_fn(libc_so: *mut c_void, name: &[u8]) -> Option<*const c_void> {
            let fn_ptr = libc::dlsym(libc_so, name.as_ptr().cast());

            if fn_ptr.is_null() {
                return None;
            }

            Some(fn_ptr)
        }

        unsafe {
            properties.read_callback_fn = load_fn(libc_so, b"__system_property_read_callback\0")
                .map(|raw| mem::transmute::<*const c_void, SystemPropertyReadCallbackFn>(raw));

            properties.find_fn = load_fn(libc_so, b"__system_property_find\0")
                .map(|raw| mem::transmute::<*const c_void, SystemPropertyFindFn>(raw));

            // Fallback for old versions of Android.
            if properties.read_callback_fn.is_none() || properties.find_fn.is_none() {
                properties.get_fn = load_fn(libc_so, b"__system_property_get\0")
                    .map(|raw| mem::transmute::<*const c_void, SystemPropertyGetFn>(raw));
            }
        }

        properties
    }

    /// Retrieve a system property.
    ///
    /// Returns None if the operation fails or the property is empty.
    ///
    /// # Example
    ///
    /// ```
    /// # use android_system_properties::AndroidSystemProperties;
    /// let properties = AndroidSystemProperties::new();
    ///
    /// if let Some(value) = properties.get("persist.sys.timezone") {
    ///     println!("{}", value);
    /// }
    /// ```
    pub fn get(&self, name: &str) -> Option<String> {
        let cname = CString::new(name).ok()?;
        self.get_from_cstr(&cname)
    }

    /// Retrieve a system property using a [`CStr`] key.
    ///
    /// Returns None if the operation fails or the property is empty.
    ///
    /// # Example
    ///
    /// ```
    /// # use android_system_properties::AndroidSystemProperties;
    /// # use std::ffi::CStr;
    /// let properties = AndroidSystemProperties::new();
    ///
    /// let key = unsafe { CStr::from_bytes_with_nul_unchecked(b"persist.sys.timezone\0") };
    /// if let Some(value) = properties.get_from_cstr(key) {
    ///     println!("{}", value);
    /// }
    /// ```
    pub fn get_from_cstr(&self, cname: &std::ffi::CStr) -> Option<String> {
        // If available, use the recommended approach to accessing properties (Android L and onward).
        if let (Some(find_fn), Some(read_callback_fn)) = (self.find_fn, self.read_callback_fn) {
            let info = unsafe { (find_fn)(cname.as_ptr()) };

            if info.is_null() {
                return None;
            }

            // `property_callback` writes the value into `result`. It is left as
            // `None` if the property's value is empty or not valid UTF-8.
            let mut result = None;

            unsafe {
                (read_callback_fn)(info, property_callback, &mut result);
            }

            return result;
        }

        // Fall back to the older approach.
        if let Some(get_fn) = self.get_fn {
            // The constant is PROP_VALUE_MAX in Android's libc/include/sys/system_properties.h
            const PROPERTY_VALUE_MAX: usize = 92;
            let mut buffer: Vec<u8> = Vec::with_capacity(PROPERTY_VALUE_MAX);
            let raw = buffer.as_mut_ptr() as *mut c_char;

            let len = unsafe { (get_fn)(cname.as_ptr(), raw) };

            if len > 0 {
                assert!(len as usize <= buffer.capacity());
                // `__system_property_get` returned `len`, so it initialized that
                // many bytes of the buffer (excluding the nul terminator).
                unsafe { buffer.set_len(len as usize); }
                String::from_utf8(buffer).ok()
            } else {
                None
            }
        } else {
            None
        }
    }
}

impl Drop for AndroidSystemProperties {
    fn drop(&mut self) {
        if !self.libc_so.is_null() {
            #[cfg(target_os = "android")]
            unsafe {
                libc::dlclose(self.libc_so);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ptr;

    struct FakeProp {
        name: &'static [u8],
        value: Option<&'static [u8]>,
        serial: u32,
    }

    static FAKE_PROPS: &[FakeProp] = &[
        FakeProp {
            name: b"persist.sys.timezone\0",
            value: Some(b"Europe/Paris\0"),
            serial: 1,
        },
        FakeProp {
            name: b"persist.sys.cleared\0",
            value: Some(b"\0"),
            serial: 2,
        },
        FakeProp {
            name: b"persist.sys.bad_utf8\0",
            value: Some(b"\xff\xfe\0"),
            serial: 3,
        },
        FakeProp {
            name: b"persist.sys.null_val\0",
            value: None,
            serial: 4,
        },
    ];

    unsafe extern "C" fn mock_find(name: *const c_char) -> *const c_void {
        let key = CStr::from_ptr(name).to_bytes_with_nul();
        for prop in FAKE_PROPS {
            if prop.name == key {
                return (prop as *const FakeProp).cast();
            }
        }
        ptr::null()
    }

    unsafe extern "C" fn mock_read_callback(
        info: *const c_void,
        callback: Callback,
        cookie: *mut Option<String>,
    ) {
        let prop = &*info.cast::<FakeProp>();
        let value_ptr = match prop.value {
            Some(bytes) => bytes.as_ptr().cast::<c_char>(),
            None => ptr::null(),
        };
        callback(cookie, prop.name.as_ptr().cast::<c_char>(), value_ptr, prop.serial);
    }

    unsafe extern "C" fn mock_get(name: *const c_char, value: *mut c_char) -> c_int {
        let key = CStr::from_ptr(name).to_bytes_with_nul();
        let bytes: &[u8] = match key {
            b"persist.sys.timezone\0" => b"Europe/Paris",
            b"ro.build.version.sdk\0" => b"34",
            b"persist.sys.cleared\0" => b"",
            b"persist.sys.bad_utf8\0" => b"\xff\xfe",
            b"persist.sys.max_len\0" => &[b'a'; 91],
            b"persist.sys.error\0" => return -1,
            _ => {
                *value = 0;
                return 0;
            }
        };
        ptr::copy_nonoverlapping(bytes.as_ptr().cast::<c_char>(), value, bytes.len());
        *value.add(bytes.len()) = 0;
        bytes.len() as c_int
    }

    #[test]
    fn read_callback_handles_empty_invalid_and_missing_properties() {
        let props = AndroidSystemProperties {
            libc_so: ptr::null_mut(),
            get_fn: None,
            find_fn: Some(mock_find),
            read_callback_fn: Some(mock_read_callback),
        };

        assert_eq!(props.get("persist.sys.timezone").as_deref(), Some("Europe/Paris"));
        assert_eq!(props.get("persist.sys.cleared"), None);
        assert_eq!(props.get("persist.sys.bad_utf8"), None);
        assert_eq!(props.get("persist.sys.null_val"), None);
        assert_eq!(props.get("persist.sys.missing"), None);
        assert_eq!(props.get("illegal\0name"), None);
    }

    #[test]
    fn legacy_get_fallback_matches_callback_semantics() {
        let props = AndroidSystemProperties {
            libc_so: ptr::null_mut(),
            get_fn: Some(mock_get),
            find_fn: None,
            read_callback_fn: None,
        };

        let key = CStr::from_bytes_with_nul(b"persist.sys.timezone\0").unwrap();
        assert_eq!(props.get_from_cstr(key).as_deref(), Some("Europe/Paris"));
        assert_eq!(props.get("ro.build.version.sdk").as_deref(), Some("34"));
        assert_eq!(props.get("persist.sys.cleared"), None);
        assert_eq!(props.get("persist.sys.bad_utf8"), None);
        assert_eq!(props.get("persist.sys.error"), None);
        assert_eq!(props.get("persist.sys.missing"), None);
        assert_eq!(props.get("persist.sys.max_len").as_deref(), Some(&*"a".repeat(91)));
    }

    #[cfg(not(target_os = "android"))]
    #[test]
    fn non_android_stub_returns_none_and_drops_cleanly() {
        let props = AndroidSystemProperties::new();
        assert_eq!(props.get("persist.sys.timezone"), None);
    }
}
