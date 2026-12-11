// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use rust_gtest_interop::prelude::*;

use std::sync::{Arc, Condvar, Mutex};

chromium::import! {
    "//mojo/public/rust/system";
    "//mojo/public/rust/system/test_util";
}

// Mimics the tests in //mojo/public/c/system/tests/core_api_unittests.cc,
// but testing the Rust API's guarantees for that functionality rather
// than the C++ API's.
#[gtest(RustSystemAPITestSuite, BasicMessageWriteAndSendTest)]
fn test_basic_message_write_and_send() {
    // Tests a basic creation of a pipe and tries to send a message over it.
    //
    // In the C API, creation of a message pipe is done by first instantiating
    // two invalid MojoHandles, passing those to MojoCreateMessagePipe,
    // and checking the result.
    //
    // In the Rust API you should never directly touch an invalid MojoHandle.
    // The MojoHandles are created under the hood here.
    let (endpoint_a, endpoint_b) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (dummy_handle, _) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    let hello =
        system::message::WritableMessage::new_with_data(b"hello", vec![dummy_handle.into()])
            .unwrap();

    let write_result = endpoint_b.write(hello.into());
    expect_true!(write_result.is_ok());

    // Attempt to read the result.
    let hello_msg = endpoint_a.read().expect("failed to read from endpoint_a");
    expect_eq!(
        String::from_utf8(hello_msg.read_bytes().unwrap().to_vec()),
        Ok("hello".to_string())
    );
    // Call the other read function just so we have some coverage of it
    // The function may only be called once per message, and it consumes the
    // message, returning a new state.
    let (_handles, bytes_only_msg) = hello_msg.read_data().unwrap();

    // Calling read_bytes is independent of read_data and can be done many
    // times.
    let _ = bytes_only_msg.read_bytes().unwrap();
    let _ = bytes_only_msg.read_bytes().unwrap();
}

#[gtest(RustSystemAPITestSuite, EmptyMessageWriteAndSendTest)]
fn test_empty_message_write_and_send() {
    // A message with no bytes and no handles is valid, and reading it should
    // produce an empty payload. Mojo may represent an empty payload with a
    // null data pointer, which can't be passed to `slice::from_raw_parts`.
    let (endpoint_a, endpoint_b) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    let empty = system::message::WritableMessage::new_with_bytes(&[]).unwrap();
    endpoint_b.write(empty.into()).unwrap();

    let empty_msg = endpoint_a.read().expect("failed to read from endpoint_a");
    expect_eq!(empty_msg.read_bytes().unwrap(), b"");

    // `read_data` also requests the handles, so check that path too.
    let (handles, bytes_only_msg) = empty_msg.read_data().unwrap();
    expect_true!(handles.is_empty());
    expect_eq!(bytes_only_msg.read_bytes().unwrap(), b"");
}

#[gtest(RustSystemAPITestSuite, AppendBytesTwiceTest)]
fn test_append_bytes_twice() {
    let (endpoint_a, endpoint_b) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    let mut msg = system::message::WritableMessage::new();
    msg.append_bytes(b"hello").unwrap();
    msg.append_bytes(b"world").unwrap();
    endpoint_b.write(msg.into()).unwrap();

    let received = endpoint_a.read().expect("failed to read from endpoint_a");
    expect_eq!(received.read_bytes().unwrap(), b"helloworld");
}

#[gtest(RustSystemAPITestSuite, AppendBytesAcrossReallocationTest)]
fn test_append_bytes_across_reallocation() {
    let (endpoint_a, endpoint_b) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    // The second piece is too big for the message's first buffer.
    let mut msg = system::message::WritableMessage::new();
    msg.append_bytes(b"hello").unwrap();
    msg.append_bytes(&[b'x'; 40]).unwrap();
    msg.append_bytes(b"world").unwrap();
    endpoint_b.write(msg.into()).unwrap();

    let received = endpoint_a.read().expect("failed to read from endpoint_a");
    let expected = [b"hello".as_slice(), &[b'x'; 40], b"world"].concat();
    expect_eq!(received.read_bytes().unwrap(), expected);
}

#[gtest(RustSystemAPITestSuite, DataPipeWriteAndSendTest)]
fn test_data_pipe_write_and_send() {
    let (producer, consumer) = system::data_pipe::create(5).unwrap();

    let hello = b"hello";
    let bytes_written =
        producer.write_with_flags(hello, system::data_pipe::WriteFlags::empty()).unwrap();
    expect_eq!(bytes_written, hello.len());

    let mut read_buffer = [std::mem::MaybeUninit::uninit(); 5];
    let bytes_read =
        consumer.read_with_flags(&mut read_buffer, system::data_pipe::ReadFlags::empty()).unwrap();

    expect_eq!(bytes_read, 5);

    // SAFETY: `read_with_flags` promises that `bytes_read` bytes are now
    // initialized
    let read_buffer: [u8; 5] = unsafe { std::mem::transmute(read_buffer) };
    expect_eq!(&read_buffer, hello);

    // TODO: implement and test two-phase read-write.
}

#[gtest(RustSystemAPITestSuite, MessagePipes_TrapSignalOnReadableTest)]
fn test_trap_signal_on_readable() {
    let (endpoint_a, endpoint_b) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    // 1. Create the trap.
    let trap = system::trap::Trap::new().expect("Failed to create trap");

    // 2. We use a Mutex/Condvar to wait for the event in the main thread.
    let hit_count = Arc::new(Mutex::new(0));
    let condvar = Arc::new(Condvar::new());

    let hit_count_clone = Arc::clone(&hit_count);
    let condvar_clone = Arc::clone(&condvar);

    let _trigger_id = trap.add_trigger(
        &endpoint_a,
        system::trap::HandleSignals::READABLE,
        system::trap::TriggerCondition::TriggerWhenSatisfied,
        move |event| {
            if event.result().is_ok() {
                let mut count = hit_count_clone.lock().unwrap();
                *count += 1;
                condvar_clone.notify_all();
            }
        },
    );

    let hit_count_clone = Arc::clone(&hit_count);
    let condvar_clone = Arc::clone(&condvar);

    let _trigger_id = trap.add_trigger(
        &endpoint_b,
        system::trap::HandleSignals::PEER_CLOSED,
        system::trap::TriggerCondition::TriggerWhenSatisfied,
        move |event| {
            if event.result().is_ok() {
                let mut count = hit_count_clone.lock().unwrap();
                *count += 1;
                condvar_clone.notify_all();
            }
        },
    );

    trap.arm().expect("Failed to arm trap");

    let hello = system::message::WritableMessage::new_with_bytes(b"hello").unwrap();
    let write_result = endpoint_b.write(hello.into());
    expect_true!(write_result.is_ok());
    {
        let count = hit_count.lock().unwrap();
        let final_count = condvar
            .wait_timeout_while(count, std::time::Duration::from_secs(2), |c| *c == 0)
            .unwrap();

        expect_eq!(*final_count.0, 1, "Should have fired once");
    }

    // Ditch the message we just sent so there's no longer an event waiting in
    // the trap.
    let _ = endpoint_a.read();

    // Need to re-arm since we specifeid the manual rearming policy
    trap.arm().expect("Failed to arm trap");

    drop(endpoint_a);
    {
        let count = hit_count.lock().unwrap();
        let final_count = condvar
            .wait_timeout_while(count, std::time::Duration::from_secs(2), |c| *c == 1)
            .unwrap();

        expect_eq!(*final_count.0, 2, "Should have fired twice");
    }
}

#[gtest(RustSystemAPITestSuite, CloseSafeTrapWithActiveTrigger)]
fn test_close_trap_with_active_trigger() {
    // Trap must do some lifecycle management/teardown of the pointers it
    // encloses when it is `drop`'d.
    //
    // Additionally we expect remove_trigger to be called on each active
    // trigger, and the associated callback to return TrapError::Cancelled.
    let trap = system::trap::Trap::new().expect("Failed to create trap");
    let (ep_a, _ep_b) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    trap.add_trigger(
        &ep_a,
        system::trap::HandleSignals::READABLE,
        system::trap::TriggerCondition::TriggerWhenSatisfied,
        move |event| {
            expect_eq!(event.result(), Err(system::trap::TrapError::Cancelled));
        },
    );
    drop(trap);
    // `drop` completed without any errors wrt pointer management and such.
}

#[gtest(RustSystemAPITestSuite, MakeRegularTrap)]
fn test_make_regular_trap() {
    let _trap = system::trap::Trap::new();
}

#[gtest(RustSystemAPITestSuite, ReportBadMessage)]
fn test_report_bad_message() {
    let (endpoint_a, endpoint_b) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let msg = system::message::WritableMessage::new_with_bytes(b"moist").unwrap();
    endpoint_b.write(msg.into()).unwrap();
    let mut received_msg = endpoint_a.read().unwrap();

    let err_msg: Arc<Mutex<String>> = Arc::new(Mutex::new("".to_string()));
    let err_msg_clone = err_msg.clone();
    let _error_handler = test_util::set_default_process_error_handler(move |msg: &str| {
        *err_msg_clone.try_lock().unwrap() = msg.to_string()
    });

    let _ = received_msg.report_bad_message("OH NO!");

    // SAFETY: We're single-threaded so this isn't racy
    expect_eq!("OH NO!".to_string(), (*err_msg.try_lock().unwrap()).clone());
}

#[gtest(RustSystemAPITestSuite, TypestateTransitions)]
fn test_typestate_transitions() {
    let (endpoint_a, endpoint_b) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (dummy_handle, _) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    // State 1: WritableMessage
    let msg: system::message::WritableMessage =
        system::message::WritableMessage::new_with_data(b"hello", vec![dummy_handle.into()])
            .unwrap();

    // State 2: SendableMessage
    let sendable_msg: system::message::SendableMessage = msg.into();
    let write_result = endpoint_b.write(sendable_msg);
    expect_true!(write_result.is_ok());

    // State 3: ReadableMessage
    let fully_readable_msg: system::message::ReadableWithHandlesMessage =
        endpoint_a.read().expect("failed to read");

    // Can read bytes in FullyReadable
    let bytes = fully_readable_msg.read_bytes().unwrap();
    expect_eq!(bytes, b"hello");

    // State 4: ReadableBytesOnlyMessage
    // (Consumes fully_readable_msg and produces bytes_only_msg)
    let (handles, bytes_only_msg): (_, system::message::ReadableBytesOnlyMessage) =
        fully_readable_msg.read_data().unwrap();
    expect_eq!(handles.len(), 1);

    // Can still read bytes in BytesOnly
    let bytes2 = bytes_only_msg.read_bytes().unwrap();
    expect_eq!(bytes2, b"hello");
}

#[gtest(RustSystemAPITestSuite, SharedBufferTest)]
fn test_shared_buffer() {
    let num_bytes: u64 = 1024;

    // Create a shared buffer of 1024 bytes.
    let handle = system::buffer::SharedBuffer::create(num_bytes).unwrap();

    // Verify that the system reports the correct size for this buffer handle.
    let size = handle.size();
    expect_eq!(size, num_bytes);

    // Map the memory into the current process's address space.
    let mut mapped = handle.map(0, num_bytes as usize).unwrap();

    // Write to the mapped memory safely using the mutable slice.
    {
        // SAFETY: We are the only ones with a mapping to this memory right now,
        // and the reference expires at the end of the block.
        let mapped_slice = unsafe { mapped.as_mut_slice() };
        mapped_slice[0] = 42;
        mapped_slice[1023] = 43;
    }

    // Duplicate the buffer handle. The shared buffer remains alive as long as
    // at least one handle to it exists.
    let duplicate = handle.clone_handle().unwrap();

    // Map the newly duplicated handle and verify the memory contents are
    // exactly what we wrote using the original handle.
    let mapped_dup = duplicate.map(0, num_bytes as usize).unwrap();

    {
        // SAFETY: We are the only ones with a mapping to this memory right now,
        // and the reference expires at the end of the block.
        let mapped_dup_slice = unsafe { mapped_dup.as_slice() };
        expect_eq!(mapped_dup_slice[0], 42);
        expect_eq!(mapped_dup_slice[1023], 43);
    }

    // MappedBuffer and SharedBuffer will safely unmap and close via Drop.
}
