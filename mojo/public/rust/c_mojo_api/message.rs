// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! This module defines (mostly) safe Rust wrappers around the Mojo message API.
//! Note that this is distinct from the message _pipe_ API in the `message_pipe`
//! module.
//!
//! Not all C API functions are included yet. More can be added as-needed by
//! following the example of existing wrappers.

chromium::import! {
  "//mojo/public/rust/c_mojo_api:mojo_c_system_bindings" as raw_ffi;
}

use crate::internal_options::declare_mojo_options;

use crate::handles::*;
use crate::result::*;

bitflags::bitflags! {
    /// The possible flags that can be passed to MojoCreateMessage
    #[derive(Clone, Copy, Default)]
    pub struct CreateMessageFlags: u32 {
        /// Do not enforce size restrictions on this message.
        const UNLIMITED_SIZE = 1 << 0;
    }
}
declare_mojo_options!(MojoCreateMessageOptions, flags: raw_ffi::MojoCreateMessageFlags);

/// Create a new message object which can be sent over a message pipe.
///
/// In its initial state the message object cannot be successfully written to a
/// message pipe, but must first have either an opaque context or
/// some serialized data attached (see `MojoSetMessageContext` and
/// `MojoAppendMessageData`).
///
/// Each message object contains a *payload* with two components: a chunk of raw
/// bytes and a list of `UntypedHandle`s. Data can be written to the payload
/// using `MojoAppendMessageData` and read using `MojoGetMessageData` or
/// `MojoGetMessageDataMut`. Appending/reading handles transfers ownership of
/// those handlers to/from the message.
///
/// # Flags:
/// - UNLIMITED_SIZE: If passed, the message's payload may grow to an arbitrary
///   size. Otherwise, Mojo will assert-fail if its payload grows past a
///   globally configured threshold.
pub fn MojoCreateMessage(flags: CreateMessageFlags) -> MessageHandle {
    let options = MojoCreateMessageOptions::new(flags.bits());
    let mut message_handle: raw_ffi::MojoMessageHandle = 0;

    // SAFETY: Both pointers are to stack data
    // Surprisingly, according to its comments, this function will not fail
    // unless the message pointer is null, which it isn't.
    unsafe {
        raw_ffi::MojoCreateMessage(options.as_ptr(), std::ptr::from_mut(&mut message_handle))
    };

    // SAFETY: we just got this handle from Mojo
    unsafe { MessageHandle::wrap_raw_value(message_handle) }
}

bitflags::bitflags! {
    /// The possible flags that can be passed to MojoAppendMessageData
    #[derive(Clone, Copy, Default)]
    pub struct AppendMessageDataFlags: u32 {
        /// Indicates that the message is now complete and its size will no longer increase.
        const COMMIT_SIZE = 1 << 0;
    }
}
declare_mojo_options!(MojoAppendMessageDataOptions, flags: raw_ffi::MojoAppendMessageDataFlags);

/// Append data to the message's payload.
///
/// This will append the contents of `bytes` and `handles` to the message's
/// internal payload buffer. Ownership of the handles is transferred to the
/// message object if this operation succeeds; otherwise, the handles are
/// returned to the caller unchanged (either all handles are appended or none).
///
/// This function will panic if you try to append more than 2^32 handles at
/// once. If you absolutely must do so, append them in chunks.
///
/// # Safety
/// If `bytes` is nonempty, then `payload_len` must be the number of bytes which
/// are already in the message's payload. If it's wrong, the payload will
/// contain uninitialized bytes.
///
/// # Flags:
/// - COMMIT_SIZE: Indicate that this is the final write operation for the
///   message. This is one way of marking the message as ready to be sent.
///
/// # Possible Error Codes:
/// - `ResourceExhausted`: if the additional payload size exceeds some
///   implementation- or embedder-defined maximum.
/// - `FailedPrecondition` if the message already has a context attached
pub unsafe fn MojoAppendMessageData(
    message: &mut MessageHandle,
    flags: AppendMessageDataFlags,
    payload_len: usize,
    bytes: &[u8],
    handles: Vec<UntypedHandle>,
) -> Result<(), (MojoError, Vec<UntypedHandle>)> {
    let Ok(num_bytes) = u32::try_from(bytes.len()) else {
        return Err((MojoError::ResourceExhausted, handles));
    };
    let options = MojoAppendMessageDataOptions::new(flags.bits());
    let raw_handles_ptr: *const raw_ffi::MojoHandle = UntypedHandle::slice_as_ptr(&handles);
    let mut buffer_ptr: *mut std::ffi::c_void = std::ptr::null_mut();
    let mut buffer_size: u32 = 0;

    // SAFETY: All pointers are to stack data, except possibly
    // `raw_handles_ptr`. `slice_as_ptr` guarantees that which is null iff
    // `handles.len()` is 0; which is permitted by the function. We're
    // passing `handles.len()` as the number of handles, so we won't read
    // past the end of `handles`.
    let result = MojoError::result_from_code(unsafe {
        raw_ffi::MojoAppendMessageData(
            message.handle_value.into(),
            num_bytes, // Additional payload size to add
            raw_handles_ptr,
            handles.len().try_into().unwrap(), // Number of handles
            options.as_ptr(),
            std::ptr::from_mut(&mut buffer_ptr),
            std::ptr::from_mut(&mut buffer_size),
        )
    });

    match result {
        Ok(()) => {
            // If `MojoAppendMessageData` succeeds, ownership of all handles is
            // transferred to the C object, so prevent Rust from double-free-ing
            // them.
            for handle in handles.into_iter() {
                std::mem::forget(handle);
            }
        }
        Err(err) => {
            return Err((err, handles));
        }
    };

    // `MojoAppendMessageData` copies the handles for us, but returns a pointer
    // to its buffer that we need to write to ourselves.
    if !bytes.is_empty() {
        // Will not panic if usize has at least 32 bits, which is true for
        // Chromium targets
        let buffer_size: usize = buffer_size.try_into().unwrap();

        // SAFETY: The API call guarantees that the buffer pointer is valid
        // and has `buffer_size` capacity. Parts of the buffer haven't been
        // written to yet, so we use `MaybeUninit`.
        let buffer: &mut [std::mem::MaybeUninit<u8>] =
            unsafe { std::slice::from_raw_parts_mut(buffer_ptr.cast(), buffer_size) };

        // The buffer starts with the bytes which were already in the payload,
        // so the new ones go after them. If `payload_len` is too big, this
        // panics instead of writing outside the buffer.
        buffer[payload_len..payload_len + bytes.len()].write_copy_of_slice(bytes);
    }

    Ok(())
}

bitflags::bitflags! {
    /// The possible flags that can be passed to MojoGetMessageData
    /// This struct is private because it's passed implicitly based on whether
    /// the `handles` argument to `MojoGetMessageDataInternal` is `Some` or `None`.
    #[derive(Clone, Copy, Default)]
    struct GetMessageDataFlags: u32 {
        /// Only retrieve the "raw bytes" parts of the payload
        const IGNORE_HANDLES = 1 << 0;
    }
}
declare_mojo_options!(MojoGetMessageDataOptions, flags: raw_ffi::MojoGetMessageDataFlags);

/// This type represents the result of calling `MojoGetMessageDataMut`; see the
/// documentation there for details.
///
/// The `BytesRef` parameter should be &mut [u8].
//  Internally, it may also be a "raw" slice (pointer + length)
pub enum GetMessageDataStatus<BytesRef> {
    Success { bytes: BytesRef, num_handles_written: usize },
    NotEnoughCapacity { num_handles_attached: u32 },
    Error(MojoError),
}

/// Retrieve the message's payload and/or any attached handles.
///
/// If `handles` is `Some` and this function is successful, it will return a
/// mutable reference to the message's underlying bytes buffer, copy the
/// attached handles into `handles`, and return the number of handles written.
/// This transfers ownership of any attached handles to the caller. Because of
/// the ownership transfer, this function may be (successfully) called at most
/// once per message without the `IGNORE_HANDLES` flag.
///
/// If `handles` is `Some` and does not have enough capacity to store all
/// attached handles, the function will return `NotEnoughCapacity` containing
/// the number of handles attached to the message.
///
/// If `handles` is `None`, then no handles will be copied and this function
/// will never return `NotEnoughCapacity`.
///
/// If something else goes wrong, the function will return a `MojoError`, or
/// panic if `handles` has more than 2^32 elements.
///
/// If you only have a shared reference to the message, you can use
/// `MojoGetMessageData` instead.
///
/// # Safety Guarantees
/// - If this function returns `Success`, then the first `num_handles_written`
///   elements of `handles` have been initialized.
///
/// # Possible Mojo Error Codes:
/// - `FailedPrecondition`: If the message is not fully serialized (use
///   `MojoSerializeMessage` or `MojoAppendMessageData` to mark it as ready for
///   transfer/reading)
/// - `NotFound`: if the message's handles have already been extracted and
///   `handles` was not `None`
/// - `Aborted`: if the message is in an unrecoverable state.
// TODO(crbug.com/498966845): Add a fully-safe equivalent that allocates memory
// for the handles instead of taking a buffer as an out-parameter, and/or one
// that takes in an initialized slice to start with.
pub fn MojoGetMessageDataMut<'a>(
    message: &'a mut MessageHandle,
    handles: Option<&mut [std::mem::MaybeUninit<UntypedHandle>]>,
) -> GetMessageDataStatus<&'a mut [u8]> {
    // Call the internal function to get a raw slice, then create a mutable
    // reference to it here.
    // SAFETY: We have a mutable reference to `message`.
    let status = unsafe { MojoGetMessageDataInternal(message, handles) };
    match status {
        GetMessageDataStatus::Success { bytes: (buffer, buffer_size), num_handles_written } => {
            GetMessageDataStatus::Success {
                // SAFETY: `MojoGetMessageDataInternal` promises this call is
                // safe, and we have a mutable reference to `message`.
                bytes: unsafe { std::slice::from_raw_parts_mut(buffer, buffer_size) },
                num_handles_written,
            }
        }
        // Other return values are just passed through unchanged
        GetMessageDataStatus::NotEnoughCapacity { num_handles_attached } => {
            GetMessageDataStatus::NotEnoughCapacity { num_handles_attached }
        }
        GetMessageDataStatus::Error(err) => GetMessageDataStatus::Error(err),
    }
}

/// Retrieve the message's payload.
///
/// If you want to retrieve any attached handles, use `MojoGetMessageDataMut`.
///
/// # Possible Error Codes:
/// - `FailedPrecondition`: If the message is not fully serialized (use
///   `MojoSerializeMessage` or `MojoAppendMessageData` to mark it as ready for
///   transfer/reading)
/// - `Aborted`: if the message is in an unrecoverable state.
pub fn MojoGetMessageData(message: &MessageHandle) -> MojoResult<&[u8]> {
    // Call the internal function to get a raw slice, then create a shared
    // reference to it here.
    // SAFETY: We aren't asking for the handles, so the message isn't modified.
    let status = unsafe { MojoGetMessageDataInternal(message, None) };
    match status {
        GetMessageDataStatus::Success { bytes: (buffer, buffer_size), .. } => {
            // SAFETY: `MojoGetMessageDataInternal` promises this call is
            // safe
            Ok(unsafe { std::slice::from_raw_parts(buffer, buffer_size) })
        }
        // This can only happen if we asked for handles.
        GetMessageDataStatus::NotEnoughCapacity { .. } => {
            unreachable!()
        }
        GetMessageDataStatus::Error(err) => Err(err),
    }
}

/// This function defines the core functionality used by the various
/// MojoGetMessageData functions. See the documentation for
/// MojoGetMessageDataMut for an explanation of its behavior and requirements.
///
/// # Safety
///
/// If `handles` is `Some`, the caller must have a mutable reference to
/// `message`.
///
/// Safety considerations:
///
/// If this function returns `Success`, then it is safe to call
/// `slice::from_raw_parts` on the contained pointer + size. If the caller has
/// a mutable reference to `message`, then it is also safe to call
/// `slice::from_raw_parts_mut`.
///
/// In both cases, the lifetime of the slice is the same as that of `message`.
unsafe fn MojoGetMessageDataInternal(
    message: &MessageHandle,
    mut handles: Option<&mut [std::mem::MaybeUninit<UntypedHandle>]>,
) -> GetMessageDataStatus<(*mut u8, usize)> {
    let flags = if handles.is_none() {
        GetMessageDataFlags::IGNORE_HANDLES
    } else {
        GetMessageDataFlags::empty()
    };
    let options = MojoGetMessageDataOptions::new(flags.bits());

    let mut buffer: *mut std::ffi::c_void = std::ptr::null_mut();
    let mut num_bytes: u32 = 0;
    let (handles_ptr, mut num_handles) = match handles.as_deref_mut() {
        // SAFETY: This cast is sound because `MaybeUninit<UntypedHandle>` has
        // the same memory layout as `UntypedHandle`, which has the same memory
        // layout as `MojoHandle`.
        Some(slice) => (std::ptr::from_mut(slice).cast(), slice.len().try_into().unwrap()),
        None => (std::ptr::null_mut(), 0),
    };

    // SAFETY: All pointers are either to stack variables, or validly null.
    // If `num_handles` is nonzero, then it contains the length of
    // `handles_ptr`, so this function will not write past the end of
    // `handles`.
    let result = MojoError::result_from_code(unsafe {
        raw_ffi::MojoGetMessageData(
            message.handle_value.into(),
            options.as_ptr(),
            std::ptr::from_mut(&mut buffer),
            std::ptr::from_mut(&mut num_bytes),
            handles_ptr,
            std::ptr::from_mut(&mut num_handles),
        )
    });

    match result {
        Ok(()) => {
            // Will not panic if usize has at least 32 bits, which is true for
            // Chromium targets
            let buffer_size: usize = num_bytes.try_into().unwrap();
            let num_handles_written: usize = num_handles.try_into().unwrap();
            // Validate all the returned handles (nonzero, not pseudohandles)
            if let Some(slice) = handles {
                for handle_slot in &mut slice[..num_handles_written] {
                    // SAFETY: `MojoGetMessageData` initialized the first
                    // `num_handles_written` elements of `slice` with
                    // `RawMojoHandle` values.
                    let raw_handle: RawMojoHandle =
                        unsafe { handle_slot.as_ptr().cast::<RawMojoHandle>().read() };
                    // SAFETY: We just got this handle from Mojo, so it is live
                    // and unowned.
                    handle_slot.write(unsafe { UntypedHandle::wrap_raw_value(raw_handle) });
                }
            }
            // Mojo may return a null buffer if the payload is empty, but slices
            // must have a non-null pointer even when they're empty.
            let buffer: *mut u8 = if buffer.is_null() {
                assert_eq!(buffer_size, 0, "Mojo returned a null buffer for a non-empty payload");
                std::ptr::dangling_mut()
            } else {
                buffer.cast()
            };
            // SAFETY: We must show that it is valid to call
            // `std::slice::from_raw_parts` on the `bytes` field of
            // the return value. If Mojo returned a null buffer, then
            // `buffer_size` is 0 and `buffer` is now dangling, which is valid
            // for an empty slice. Otherwise, `buffer` and `buffer_size`
            // were obtained by calling `MojoGetMessageData`, so we trust that
            // they are valid, aligned, readable, etc.
            // The buffer is readable as long as the message is alive, and the
            // type of this function ensures that the lifetime of
            // the resulting reference is the same as that of
            // `message`. If `message` is writable, then the buffer
            // is also writable.
            return GetMessageDataStatus::Success {
                bytes: (buffer, buffer_size),
                num_handles_written,
            };
        }
        Err(MojoError::ResourceExhausted) => {
            // ResourceExhausted indicates that the provided handles buffer
            // wasn't large enough. In this case, `num_handles` has
            // been filled in.
            return GetMessageDataStatus::NotEnoughCapacity { num_handles_attached: num_handles };
        }
        Err(e) => return GetMessageDataStatus::Error(e),
    }
}

/// Tell the underlying mojo system that this message was malformed, which
/// will trigger the error handler which was set up during mojo
/// initialization.
///
/// Typically this will result in the process that created the message being
/// terminated. Note that reporting a bad message does not stop the _current_
/// process from running.
// I'm not entirely sure if it's safe to call this concurrently from multiple
// threads, so I'm requiring &mut for safety.
pub fn MojoNotifyBadMessage(message: &mut MessageHandle, error_msg: &str) {
    // SAFETY: The option pointer is allowed to be be null. The string parts
    // were constructed from an &str, and will not be retained by C code
    // after the function returns.
    let ret = unsafe {
        raw_ffi::MojoNotifyBadMessage(
            message.handle_value.into(),
            error_msg.as_ptr().cast(),
            error_msg.len().try_into().unwrap(),
            std::ptr::null(), // Options pointer
        )
    };
    // This should only fail if the message handle is invalid and we guarantee
    // that it's valid as part of this type.
    debug_assert!(MojoError::result_from_code(ret).is_ok())
}
