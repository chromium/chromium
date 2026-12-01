// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use rust_gtest_interop::prelude::*;

use std::sync::{Arc, Mutex, OnceLock};

chromium::import! {
    "//mojo/public/rust/bindings";
    "//mojo/public/rust/bindings/test:bindings_unittests_mojom_rust";
    "//mojo/public/rust/mojom_value_parser";
    "//mojo/public/rust/system";
    "//mojo/public/rust/system/test_util";
    "//base:run_loop";
    "//base/test:task_environment";
    "//base:sequenced_task_runner";
}

use bindings::message::MojomMessage;
use bindings::message_header::{MessageHeader, MessageHeaderFlags};
use bindings::receiver::{PendingAssociatedReceiver, PendingReceiver, Receiver};
use bindings::remote::{PendingAssociatedRemote, PendingRemote, Remote};
use bindings::CxxPendingAssociatedEndpoint;
use bindings_unittests_mojom_rust::bindings_unittests as test_mojom;
use run_loop::RunLoop;
use system::mojo_types::UntypedHandle;
use system::scoped_handle_interop::ScopedMessagePipeHandleWrapper;

use test_mojom::{AssociatedSender, HandleService, MathService, TwoInts, TypemapService};

use crate::cxx::ffi;
use crate::rust_associated_sender::RustAssociatedSender;
use crate::state_objects::*;

#[gtest(RustBindingsAPI, MessagePipeWatcherBasicTests)]
fn test_watcher_basic() {
    // Exercise the various watcher methods so we have some coverage
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    use bindings::message_pipe_watcher::{MessagePipeWatcher, ResponseSender};
    use system::message::{ReadableWithHandlesMessage, WritableMessage};
    use system::message_pipe::MessageEndpoint;

    let (sender, receiver) = MessageEndpoint::create_pipe().unwrap();

    let received_messages: Arc<Mutex<Vec<String>>> = Arc::new(Mutex::new(Vec::new()));
    let received_messages_clone = Arc::clone(&received_messages);

    // When we receive a message at the receiver, store it in
    // `received_messages` and send a simple response.
    let receiver_msg_handler = move |raw_msg: ReadableWithHandlesMessage,
                                     sender: ResponseSender| {
        let msg_contents = String::from_utf8(raw_msg.read_bytes().unwrap().to_vec()).unwrap();
        received_messages_clone.lock().unwrap().push(msg_contents);
        sender.try_send_response(WritableMessage::new_with_bytes(b"Got it!").unwrap().into());
    };

    let run_loop = RunLoop::new();
    let quit_loop = run_loop.get_quit_closure();

    let mut response_count = 0;

    // When we get a response, just increment a counter. Once we've gotten
    // three, all messages have arrived, so stop running tasks
    let sender_msg_handler = move |_, _| {
        response_count += 1;
        if response_count >= 3 {
            quit_loop();
        }
    };

    let sender = MessagePipeWatcher::new(sender, sender_msg_handler, None, true).unwrap();
    let receiver = MessagePipeWatcher::new(receiver, receiver_msg_handler, None, true).unwrap();

    // Send some messages through; this should trigger the handler twice
    sender.send_message(WritableMessage::new_with_bytes(b"Message 1").unwrap().into()).unwrap();
    sender.send_message(WritableMessage::new_with_bytes(b"Message 2").unwrap().into()).unwrap();
    // Send a message the other way and make sure it arrived
    receiver
        .send_message(WritableMessage::new_with_bytes(b"From Receiver").unwrap().into())
        .unwrap();

    run_loop.run();

    drop(sender);

    // Make sure we got 2 (the system handler ensures we got 3 responses)
    expect_eq!(2, received_messages.lock().unwrap().len());
}

#[gtest(RustBindingsAPI, MessagePipeWatcherDisconnectTests)]
fn test_watcher_disconnect() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    use bindings::message_pipe_watcher::MessagePipeWatcher;
    use system::message_pipe::MessageEndpoint;

    let (sender, receiver) = MessageEndpoint::create_pipe().unwrap();

    let receiver_msg_handler = |_, _| {};

    let run_loop = RunLoop::new();
    let quit_loop = run_loop.get_quit_closure();

    // When we get a disconnect notification, we're done for the day
    let receiver_disconnect_handler = move || quit_loop();

    let receiver = MessagePipeWatcher::new(
        receiver,
        receiver_msg_handler,
        Some(Box::new(receiver_disconnect_handler)),
        true,
    )
    .unwrap();

    expect_true!(receiver.is_connected());

    // This will send a disconnect notification
    drop(sender);

    // Wait for it...
    run_loop.run();

    // Now we're no longer connected.
    expect_false!(receiver.is_connected());
}

#[gtest(RustBindingsAPI, MessagePipeWatcherDisconnectImmediatelyTests)]
fn test_watcher_disconnect_immediately() {
    // Make sure things work fine if a watcher is constructed with an endpoint
    // whose counterpoint has already been dropped.
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    use bindings::message_pipe_watcher::MessagePipeWatcher;
    use system::message_pipe::MessageEndpoint;

    let (sender, receiver) = MessageEndpoint::create_pipe().unwrap();

    let ran_disconnect_handler = Arc::new(Mutex::new(false));
    let ran_disconnect_handler_clone = Arc::clone(&ran_disconnect_handler);

    let run_loop = RunLoop::new();
    let quit_loop = run_loop.get_quit_closure();

    let receiver_disconnect_handler = move || {
        *ran_disconnect_handler_clone.lock().unwrap() = true;
        quit_loop();
    };

    drop(sender);
    let receiver = MessagePipeWatcher::new(
        receiver,
        |_, _| {},
        Some(Box::new(receiver_disconnect_handler)),
        true,
    )
    .unwrap();

    run_loop.run();

    expect_false!(receiver.is_connected());
    expect_true!(*ran_disconnect_handler.lock().unwrap());
}

#[gtest(RustBindingsAPI, MessagePipeWatcherPauseResume)]
fn test_watcher_pause_resume() {
    use bindings::message_pipe_watcher::MessagePipeWatcher;
    use system::message::WritableMessage;
    use system::message_pipe::MessageEndpoint;

    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (sender, receiver) = MessageEndpoint::create_pipe().unwrap();
    let messages = Arc::new(Mutex::new(Vec::new()));
    let received = messages.clone();
    let disconnected = Arc::new(Mutex::new(false));
    let on_disconnect = disconnected.clone();
    let watcher = MessagePipeWatcher::new(
        receiver,
        move |message, _| received.lock().unwrap().push(message.read_bytes().unwrap().to_vec()),
        Some(Box::new(move || *on_disconnect.lock().unwrap() = true)),
        true,
    )
    .unwrap();

    // Pause after a readable notification has already queued its task.
    sender.write(WritableMessage::new_with_bytes(b"first").unwrap().into()).unwrap();
    watcher.pause_processing();
    sender.write(WritableMessage::new_with_bytes(b"second").unwrap().into()).unwrap();
    drop(sender);

    RunLoop::new().run_until_idle();
    expect_true!(messages.lock().unwrap().is_empty());
    expect_false!(*disconnected.lock().unwrap());

    // Repeated resumes must not schedule duplicate reads, including when the
    // resume comes from a thread without a default sequenced task runner.
    let watcher = std::thread::spawn(move || {
        watcher.begin_processing();
        watcher.begin_processing();
        watcher
    })
    .join()
    .unwrap();

    RunLoop::new().run_until_idle();
    expect_eq!(*messages.lock().unwrap(), vec![b"first".to_vec(), b"second".to_vec()]);
    expect_true!(*disconnected.lock().unwrap());

    // Resuming a disconnected watcher should be harmless.
    watcher.begin_processing();
    RunLoop::new().run_until_idle();
}

#[gtest(RustBindingsAPI, MessagePipeWatcherPauseBeforeDisconnect)]
fn test_watcher_pause_before_disconnect() {
    use bindings::message_pipe_watcher::MessagePipeWatcher;
    use system::message_pipe::MessageEndpoint;

    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (sender, receiver) = MessageEndpoint::create_pipe().unwrap();
    let disconnected = Arc::new(Mutex::new(false));
    let on_disconnect = disconnected.clone();
    let watcher = MessagePipeWatcher::new(
        receiver,
        |_, _| {},
        Some(Box::new(move || *on_disconnect.lock().unwrap() = true)),
        true,
    )
    .unwrap();

    // Closing the peer while paused should only become visible on resume.
    watcher.pause_processing();
    drop(sender);
    RunLoop::new().run_until_idle();
    expect_false!(*disconnected.lock().unwrap());
    expect_true!(watcher.is_connected());

    watcher.begin_processing();
    RunLoop::new().run_until_idle();
    expect_true!(*disconnected.lock().unwrap());
    expect_false!(watcher.is_connected());
}

#[gtest(RustBindingsAPI, MessagePipeWatcherDisconnectDoesNotOvertakePause)]
fn test_watcher_disconnect_does_not_overtake_pause() {
    use bindings::message_pipe_watcher::MessagePipeWatcher;
    use system::message_pipe::MessageEndpoint;

    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (sender, receiver) = MessageEndpoint::create_pipe().unwrap();
    let paused = Arc::new(Mutex::new(false));
    let paused_in_handler = paused.clone();
    let paused_in_task = paused.clone();
    let disconnected = Arc::new(Mutex::new(false));
    let on_disconnect = disconnected.clone();
    let watcher = Arc::new(
        MessagePipeWatcher::new(
            receiver,
            |_, _| {},
            Some(Box::new(move || {
                expect_false!(*paused_in_handler.lock().unwrap());
                *on_disconnect.lock().unwrap() = true;
            })),
            true,
        )
        .unwrap(),
    );

    drop(sender);

    // The disconnect handler must either run before this pause, or wait until
    // we resume. It can't run while we're paused.
    let watcher_for_pause = watcher.clone();
    sequenced_task_runner::SequencedTaskRunnerHandle::get_current_default().unwrap().post_task(
        move || {
            watcher_for_pause.pause_processing();
            *paused_in_task.lock().unwrap() = true;
        },
    );
    RunLoop::new().run_until_idle();

    // After resuming and draining the task queue, the handler must have run.
    *paused.lock().unwrap() = false;
    watcher.begin_processing();
    RunLoop::new().run_until_idle();
    expect_true!(*disconnected.lock().unwrap());
}

#[gtest(RustBindingsAPI, MessagePipeWatcherPauseFromHandler)]
fn test_watcher_pause_from_handler() {
    use bindings::message_pipe_watcher::MessagePipeWatcher;
    use system::message::WritableMessage;
    use system::message_pipe::MessageEndpoint;

    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (sender, receiver) = MessageEndpoint::create_pipe().unwrap();
    let count = Arc::new(Mutex::new(0));
    let received = count.clone();
    let watcher: Arc<MessagePipeWatcher> =
        Arc::new_cyclic(|weak: &std::sync::Weak<MessagePipeWatcher>| {
            let weak = weak.clone();
            MessagePipeWatcher::new(
                receiver,
                move |_, _| {
                    *received.lock().unwrap() += 1;
                    weak.upgrade().unwrap().pause_processing();
                },
                None,
                false,
            )
            .unwrap()
        });

    sender.write(WritableMessage::new_with_bytes(b"first").unwrap().into()).unwrap();
    sender.write(WritableMessage::new_with_bytes(b"second").unwrap().into()).unwrap();

    // The first callback pauses the watcher, leaving the second message queued.
    watcher.begin_processing();
    RunLoop::new().run_until_idle();
    expect_eq!(*count.lock().unwrap(), 1);

    watcher.begin_processing();
    watcher.begin_processing();
    RunLoop::new().run_until_idle();
    expect_eq!(*count.lock().unwrap(), 2);

    // Dropping a paused watcher must still close the pipe.
    drop(watcher);
    expect_true!(sender.write(WritableMessage::new_with_bytes(b"closed").unwrap().into()).is_err());
}

#[gtest(RustBindingsAPI, RemoteReceiverWrapMathTest)]
fn test_remote_receiver_wrapping() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let mut wrapping_remote = pending_remote.bind();
    let _wrapping_receiver = pending_receiver.bind(WrappingMathService {});

    // Send some messages!
    wrapping_remote.Add(1, 2, |n| expect_eq!(n, 3));
    wrapping_remote.Add(1, u32::MAX, |n| expect_eq!(n, 0));
    wrapping_remote.AddTwoInts(TwoInts { a: 7, b: 12 }, move |n| {
        expect_eq!(n, 19);
        quit();
    });

    run_loop.run();
}

#[gtest(RustBindingsAPI, RemoteReceiverSatMathTest)]
fn test_remote_receiver_saturating() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    // We can use the same constructor call as in the previous test,
    // but for a different type of state object!
    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let mut saturating_remote = pending_remote.bind();
    let _saturating_receiver = pending_receiver.bind(SaturatingMathService {});

    // Send some more messages!
    saturating_remote.Add(1, 2, |n| expect_eq!(n, 3));
    saturating_remote.Add(1, u32::MAX, |n| expect_eq!(n, u32::MAX)); // Saturating!
    saturating_remote.AddTwoInts(TwoInts { a: 7, b: 12 }, move |n| {
        expect_eq!(n, 19);
        quit();
    });

    run_loop.run();
}

#[gtest(RustBindingsAPI, RemoteReceiverNotifMathTest)]
fn test_remote_receiver_notifying() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    // Tracks the sum of all things we've added together
    let sum = Arc::new(Mutex::new(0));
    let sum_clone = Arc::downgrade(&sum);

    let add_to_sum = move |n| *sum_clone.upgrade().unwrap().try_lock().unwrap() += n;

    let mut notifying_remote = pending_remote.bind();
    let _notifying_receiver = pending_receiver.bind(NotifyingMathService { f: add_to_sum });

    // Send some more messages!
    notifying_remote.Add(1, 2, |n| expect_eq!(n, 3));
    notifying_remote.Add(4, 5, |n| expect_eq!(n, 9));
    notifying_remote.AddTwoInts(TwoInts { a: 7, b: 12 }, move |n| {
        expect_eq!(n, 19);
        quit();
    });

    run_loop.run();

    // 1 + 2 + 3 + 4 + 7 + 12 = 31
    expect_eq!(Arc::into_inner(sum).unwrap().into_inner().unwrap(), 31);
}
#[gtest(RustBindingsAPI, EmptyResponseTest)]
fn test_empty_response() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let mut remote = pending_remote.bind();
    let _receiver = pending_receiver.bind(SaturatingMathService {});

    // Gets no response at all
    remote.DoNothing();

    let acked = Arc::new(Mutex::new(false));
    let acked_clone = acked.clone();

    // Gets an empty response, which should trigger the response callback.
    remote.DoNothingWithAck(move || {
        *acked_clone.lock().unwrap() = true;
        quit();
    });

    run_loop.run();

    expect_true!(*acked.lock().unwrap());
}

/// The same method, but acknowledged by a C++ receiver.
///
/// This is the cross-language half of the contract: the Rust remote has to
/// mark the outgoing request as expecting a response, or the C++ receiver's
/// validator rejects it as a bad message.
#[gtest(RustBindingsAPI, EmptyResponseCppReceiverTest)]
fn test_empty_response_cpp_receiver() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    // Pass the receiver handle to C++ and bind it there
    let receiver_wrapper =
        system::scoped_handle_interop::ScopedMessagePipeHandleWrapper::from_message_endpoint(
            pending_receiver.into_endpoint(),
        );
    let _cpp_receiver = crate::cxx::ffi::CreatePlusSevenMathService(receiver_wrapper);

    let mut remote = pending_remote.bind();

    let acked = Arc::new(Mutex::new(false));
    let acked_clone = acked.clone();
    remote.DoNothingWithAck(move || {
        *acked_clone.lock().unwrap() = true;
        quit();
    });

    run_loop.run();

    expect_true!(*acked.lock().unwrap());
}

#[gtest(RustBindingsAPI, CppReceiverTest)]
fn test_cpp_receiver() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    // Pass the receiver handle to C++ and bind it there
    let receiver_wrapper =
        ScopedMessagePipeHandleWrapper::from_message_endpoint(pending_receiver.into_endpoint());
    let _cpp_receiver = ffi::CreatePlusSevenMathService(receiver_wrapper);

    let mut remote = pending_remote.bind();

    // These messages must have been processed in C++ because the C++
    // implementation is the only one that adds 7 to all its results!
    remote.Add(1, 2, |n| expect_eq!(n, 10));
    remote.Add(10, 20, |n| expect_eq!(n, 37));
    remote.AddTwoInts(TwoInts { a: 100, b: 50 }, move |n| {
        expect_eq!(n, 157);
        quit();
    });

    run_loop.run();
}

#[gtest(RustBindingsAPI, CppRemoteTest)]
fn test_cpp_remote() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    // Track the running sum of all additions we perform.
    let sum = Arc::new(Mutex::new(0));
    let sum_clone = Arc::clone(&sum);

    let notifying_service = NotifyingMathService {
        f: move |n| {
            let mut sum = sum_clone.lock().unwrap();
            *sum += n;
        },
    };

    let _receiver = pending_receiver.bind(notifying_service);

    // Pass the remote handle to C++ and have it send messages.
    // This call blocks until all responses are received.
    let remote_wrapper =
        ScopedMessagePipeHandleWrapper::from_message_endpoint(pending_remote.into_endpoint());
    ffi::TestRemoteFromCpp(remote_wrapper);

    // These messages must have come from C++ because `TestRemoteFromCpp` is
    // the only testing function that adds things to a total of 22!
    expect_eq!(*sum.lock().unwrap(), 22);
}

/// This function tests that we can send handles via mojom messages and then
/// successfully use them afterwards (so they didn't get corrupted, re-ordered,
/// etc. during transit).
///
/// This test is meant to compensate for the fact that we can't compare handles
/// directly; we get some confidence that we're passing them correctly because
/// afterwards, they work as expected.
#[gtest(RustBindingsAPI, HandlePassingTest)]
fn test_handle_passing() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (handle_pending_remote, handle_pending_receiver) =
        PendingRemote::<dyn test_mojom::HandleService>::new_pipe().unwrap();
    let mut handle_remote = handle_pending_remote.bind();

    // Make a bunch of pairs so there's some room for things to go wrong
    let (math_remote1, math_receiver1) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let (math_remote2, math_receiver2) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let (math_remote3, math_receiver3) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let (math_remote4, math_receiver4) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    let mut math_remote1 = math_remote1.bind();
    let mut math_remote2 = math_remote2.bind();
    let mut math_remote3 = math_remote3.bind();
    let mut math_remote4 = math_remote4.bind();

    // Treat math_receiver4 as an untyped handle for the purpose of the test.
    let h4 = UntypedHandle::from(math_receiver4.into_endpoint());

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let math_receivers = Arc::new(Mutex::new(Vec::new()));
    let math_receivers_clone = Arc::clone(&math_receivers);

    // When we receive a message with the 4 handles, bind each of them to a
    // NotifyingMathService that expects to get a specific result each time
    // it's called. This lets us ensure that our messages are going to the
    // _right_ receiver.
    let handle_service = HandleServiceImpl {
        f: move |h1, h2, h3, h4| {
            let mut recvs = math_receivers_clone.lock().unwrap();
            // We use a helper closure: Bind the given handle and set it to
            // expect a result of `expected`.
            let mut bind = |handle, expected: u32| {
                let service = NotifyingMathService {
                    f: Box::new(move |n| expect_eq!(n, expected)) as Box<dyn FnMut(u32) + Send>,
                };
                recvs.push(PendingReceiver::<dyn MathService>::new(handle).bind(service));
            };
            bind(h1, 2);
            bind(h2, 4);
            bind(h3, 6);
            bind(h4.into(), 8);
        },
    };

    let _handle_receiver = handle_pending_receiver.bind(handle_service);

    handle_remote.PassHandles(
        math_receiver1.into_endpoint(),
        math_receiver2.into_endpoint(),
        math_receiver3.into_endpoint(),
        h4,
    );

    let responses_received = Arc::new(Mutex::new(0));
    let responses_received_clone = Arc::clone(&responses_received);
    let quit_arc = Arc::new(quit);

    let send_request = |remote: &mut bindings::remote::Remote<dyn MathService>, expected| {
        let responses_received_inner = Arc::clone(&responses_received_clone);
        let quit_inner = Arc::clone(&quit_arc);
        remote.Add(expected, 0, move |n| {
            expect_eq!(expected, n);

            // Quit the run loop after we've gotten all 4 responses
            let mut count = responses_received_inner.lock().unwrap();
            *count += 1;
            if *count == 4 {
                (quit_inner)();
            }
        });
    };

    send_request(&mut math_remote1, 2);
    send_request(&mut math_remote2, 4);
    send_request(&mut math_remote3, 6);
    send_request(&mut math_remote4, 8);

    run_loop.run();

    expect_eq!(*responses_received.lock().unwrap(), 4);
}

#[gtest(RustBindingsAPI, DisconnectHandlersTest)]
fn test_disconnect_handlers() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    // Test Receiver disconnect handler
    let run_loop = RunLoop::new();
    let quit_loop = run_loop.get_quit_closure();

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let _receiver = pending_receiver.bind_with_options(
        SaturatingMathService {},
        None,
        Some(Box::new(quit_loop)),
    );
    drop(pending_remote);

    run_loop.run();

    // Test Remote disconnect handler
    let run_loop = RunLoop::new();
    let quit_loop = run_loop.get_quit_closure();

    // Test Receiver disconnect handler
    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let _remote = pending_remote.bind_with_options(None, Some(Box::new(quit_loop)));
    drop(pending_receiver);

    run_loop.run();
}

#[gtest(RustBindingsAPI, SelfOwnedReceiverTest)]
fn test_self_owned_receiver() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();

    let run_loop = RunLoop::new();
    let quit_loop = Box::new(run_loop.get_quit_closure());

    let dropped = Arc::new(Mutex::new(false));
    let dropped_clone = Arc::clone(&dropped);

    let service = DropNotifyingService { dropped, quit_loop };

    // Create a self-owned receiver.
    let self_owned = pending_receiver.bind_self_owned(service);

    // Disconnect the pipe. This should trigger the disconnect handler, which
    // will drop the receiver, which will drop the service.
    drop(pending_remote);

    run_loop.run();

    expect_true!(*dropped_clone.lock().unwrap());
    expect_true!(self_owned.upgrade().is_none());
}

#[gtest(RustBindingsAPI, CppToRustHandoverTest)]
fn test_cpp_to_rust_handover() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    // Create a PlusSevenMathService and bind it, all in C++.
    let mut _service = cxx::UniquePtr::null();
    let mut remote_wrapper = cxx::UniquePtr::null();
    ffi::CreatePlusSevenMathServiceAndRemote(&mut _service, &mut remote_wrapper);

    // Convert the C++ endpoint to the equivalent Rust version.
    // Since we use the scoped_handle_interop types, this doesn't require
    // `unsafe`!
    let remote_endpoint =
        ScopedMessagePipeHandleWrapper::into_message_endpoint(remote_wrapper).unwrap();
    let pending_remote = PendingRemote::<dyn MathService>::new(remote_endpoint);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let mut remote = pending_remote.bind();

    // Simple test message
    remote.Add(5, 10, move |n| {
        expect_eq!(n, 22); // PlusSevenMathService adds 7 to all its operations.
        quit();
    });

    run_loop.run();
}

#[gtest(RustBindingsAPI, TypemappingTest)]
fn test_typemapping() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn TypemapService>::new_pipe().unwrap();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let mut remote = pending_remote.bind();

    let _receiver = pending_receiver.bind(TypemapServiceImpl {});

    remote.Echo(test_mojom::MyCustomStruct { value: 42 }, move |res| {
        expect_eq!(res.value, 42);
        quit();
    });

    run_loop.run();
}

/// This is a helper function for setting up tests which use associated
/// interfaces.
///
/// Initial setup: In order to ensure that associated endpoints work, we need
/// to send messages between them. In order to do that, we need to
/// 1. Set up a real message pipe
/// 2. Send some pending associated endpoints across it
/// 3. Send messages across the associated pairs.
///
/// In order to do (3), we store one end of each associated pair in the
/// `AssociatedSenderImpl` object. We keep a clone of the object around which
/// shares its data with the original, so we can access the contained
/// endpoints during testing.
///
/// This function returns a set of associated interfaces, with one end of each
/// pair contained in the returned `AssociatedSenderImpl` and the other ends are
/// provided individually, in the same order as the fields in the `Impl`. The
/// function also provides the original Remote and Receiver to keep the
/// underlying message pipe alive.
///
/// This function also exercises the serialization code for associated
/// endpoints, checking that it works both before and after the other endpoint
/// is bound to a sequence.
#[allow(clippy::type_complexity)] // Yes, yes it is.
fn init_associated_test() -> (
    Remote<dyn AssociatedSender>,
    Receiver<AssociatedSenderImpl>,
    AssociatedSenderImpl,
    PendingAssociatedReceiver<dyn MathService>,
    PendingAssociatedRemote<dyn MathService>,
    PendingAssociatedRemote<dyn MathService>,
    PendingAssociatedReceiver<dyn MathService>,
) {
    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    // This state object holds the other end of associated endpoints that are
    // sent across the pipe. We'll clone it so we can get them out again
    // afterwards.
    let assoc_impl = AssociatedSenderImpl::new();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let mut remote = pending_remote.bind();
    let receiver = pending_receiver.bind(assoc_impl.clone());

    let (assoc_p_rem_1, assoc_p_rec_1) = PendingAssociatedRemote::new_pair();
    let (assoc_p_rem_2, assoc_p_rec_2) = PendingAssociatedRemote::new_pair();
    let assoc_p_rem_3: Arc<OnceLock<PendingAssociatedRemote<dyn MathService>>> =
        Arc::new(OnceLock::new());
    let assoc_p_rec_4: Arc<OnceLock<PendingAssociatedReceiver<dyn MathService>>> =
        Arc::new(OnceLock::new());

    let assoc_p_rem_3_clone = assoc_p_rem_3.clone();
    let assoc_p_rec_4_clone = assoc_p_rec_4.clone();

    remote.SendRemote(assoc_p_rem_1);
    remote.SendReceiver(assoc_p_rec_2);
    remote.RequestRemote(move |p_rem| {
        assoc_p_rem_3_clone.set(p_rem).unwrap();
    });
    remote.RequestReceiver(move |p_rec| {
        assoc_p_rec_4_clone.set(p_rec).unwrap();
        quit();
    });

    run_loop.run();

    return (
        remote,
        receiver,
        assoc_impl,
        assoc_p_rec_1,
        assoc_p_rem_2,
        Arc::into_inner(assoc_p_rem_3).unwrap().into_inner().unwrap(),
        Arc::into_inner(assoc_p_rec_4).unwrap().into_inner().unwrap(),
    );
}

/// Helper for creating a single-argument closure that increments the count in
/// $arc, checks that it has an expected value, and also checks that the
/// argument to closure itself has the expected value.
///
/// The final `quit` argument is optional. If present, `$quit()` will be run at
/// the end of the closure.
macro_rules! math_response_closure {
    ($arc:ident, $expected_count:expr, $expected_arg:expr $(, $quit:ident)?) => {{
        let arc_clone = Arc::clone(&$arc);
        move |n| {
            expect_eq!(n, $expected_arg);
            let mut count = arc_clone.lock().unwrap();
            expect_eq!(*count, $expected_count);
            *count += 1;
            $($quit())?
        }
    }};
}

#[gtest(RustBindingsAPI, TestAssociatedEndpoints)]
fn test_associated_endpoints() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (_rem, _rec, assoc_impl, _assoc_p_rec_1, assoc_p_rem_2, assoc_p_rem_3, _assoc_p_rec_4) =
        init_associated_test();

    // Corresponds to the `PendingAssociatedReceiver<dyn MathService>` in
    // `assoc_impl`
    let mut wrapping_remote = assoc_p_rem_2.bind();
    // Corresponds to the `AssociatedReceiver<SaturatingMathService>` in
    // `assoc_impl`
    let mut saturating_remote = assoc_p_rem_3.bind();
    let _wrapping_receiver =
        assoc_impl.send_receiver.lock().unwrap().take().unwrap().bind(WrappingMathService {});

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let responses_received = Arc::new(Mutex::new(0));

    // Send some messages!
    wrapping_remote.Add(1, 2, math_response_closure!(responses_received, 0, 3));
    saturating_remote.Add(1, 2, math_response_closure!(responses_received, 1, 3));

    wrapping_remote.Add(1, u32::MAX, math_response_closure!(responses_received, 2, 0));
    saturating_remote.Add(1, u32::MAX, math_response_closure!(responses_received, 3, u32::MAX));

    wrapping_remote
        .AddTwoInts(TwoInts { a: 7, b: 12 }, math_response_closure!(responses_received, 4, 19));
    saturating_remote.AddTwoInts(
        TwoInts { a: 7, b: 12 },
        math_response_closure!(responses_received, 5, 19, quit),
    );

    run_loop.run();
}

// Test that messages for an unbound endpoint aren't delivered until it's bound,
// and that they block future messages.
#[gtest(RustBindingsAPI, TestAssociatedLateBinding)]
fn test_associated_late_binding() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (_rem, _rec, assoc_impl, _assoc_p_rec_1, assoc_p_rem_2, assoc_p_rem_3, _assoc_p_rec_4) =
        init_associated_test();

    // Corresponds to the `PendingAssociatedReceiver<dyn MathService>` in
    // `assoc_impl`
    let mut wrapping_remote = assoc_p_rem_2.bind();
    // Corresponds to the `AssociatedReceiver<SaturatingMathService>` in
    // `assoc_impl`
    let mut saturating_remote = assoc_p_rem_3.bind();

    let responses_received = Arc::new(Mutex::new(0));

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    // This should be delivered and run immediately
    saturating_remote.Add(1, u32::MAX, math_response_closure!(responses_received, 0, u32::MAX));

    // We haven't bound the wrapping receiver yet, so this should be queued
    // until we do
    wrapping_remote.Add(1, u32::MAX, math_response_closure!(responses_received, 1, 0));

    // This should be queued until the previous message is processed.
    saturating_remote.Add(1, 9, math_response_closure!(responses_received, 2, 10, quit));

    // Run until there's nothing left to do; this should run just the first task
    let run_loop_idle = RunLoop::new();
    run_loop_idle.run_until_idle();
    expect_eq!(*responses_received.lock().unwrap(), 1);

    // Now bind the receiver and try again
    let _receiver =
        assoc_impl.send_receiver.lock().unwrap().take().unwrap().bind(WrappingMathService {});

    run_loop.run();

    expect_eq!(*responses_received.lock().unwrap(), 3);
}

/// Tests creating and passing associated endpoints between Rust (managing the
/// primary remote) and C++ (managing the primary receiver).
///
/// Covers:
/// 1. Passing a Rust associated remote to C++, where C++ invokes it.
/// 2. Passing a Rust associated receiver to C++, where C++ binds it and Rust
///    invokes it.
/// 3. Requesting an associated remote created by C++ and invoking it from Rust.
/// 4. Requesting an associated receiver created by C++ and binding it in Rust.
/// 5. Passing handles (message pipes and untyped handles) across an associated
///    endpoint from a Rust remote to a C++ receiver.
#[gtest(RustBindingsAPI, TestCppAssociatedSender)]
fn test_cpp_associated_sender() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    {
        let (pending_remote, pending_receiver) =
            PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();

        let receiver_wrapper =
            ScopedMessagePipeHandleWrapper::from_message_endpoint(pending_receiver.into_endpoint());
        ffi::CreateCppAssociatedSender(receiver_wrapper);

        let mut remote = pending_remote.bind();

        let count = Arc::new(Mutex::new(0));

        // Vectors to keep endpoints alive
        let active_remotes = Arc::new(Mutex::new(Vec::new()));
        let active_receivers = Arc::new(Mutex::new(Vec::new()));

        // 1. Send Remote to C++
        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();
        let (math_rem, math_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
        let _math_receiver =
            math_rec.bind(NotifyingMathService { f: math_response_closure!(count, 0, 3, quit) });
        remote.SendRemote(math_rem);
        run_loop.run();

        // 2. Send Receiver to C++
        let (math_rem2, math_rec2) = PendingAssociatedRemote::<dyn MathService>::new_pair();
        let mut math_remote2 = math_rem2.bind();
        remote.SendReceiver(math_rec2);

        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();
        // Recall that C++ PlusSevenMathService adds 7 to the result
        math_remote2.Add(10, 20, math_response_closure!(count, 1, 37, quit));
        run_loop.run();

        // 3. Request Remote from C++
        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();
        let response_handler = math_response_closure!(count, 2, 17, quit);
        let active_remotes_clone = active_remotes.clone();
        remote.RequestRemote(move |math_rem| {
            let mut math_remote = math_rem.bind();
            math_remote.Add(5, 5, response_handler);
            active_remotes_clone.lock().unwrap().push(math_remote);
        });
        run_loop.run();

        // 4. Request Receiver from C++
        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();
        let f = math_response_closure!(count, 3, 50, quit);
        let active_receivers_clone = active_receivers.clone();
        remote.RequestReceiver(move |math_rec| {
            let receiver = math_rec.bind(NotifyingMathService { f });
            active_receivers_clone.lock().unwrap().push(receiver);
        });
        run_loop.run();

        // 5. Send a HandleService associated receiver to C++, pass handles
        //    across the associated endpoint, and verify by sending a message
        //    over the passed pipe.
        let (handle_rem, handle_rec) = PendingAssociatedRemote::<dyn HandleService>::new_pair();
        let mut handle_remote = handle_rem.bind();
        remote.SendHandleReceiver(handle_rec);

        let (math_rem5, math_rec5) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
        let mut math_remote5 = math_rem5.bind();
        let (p2, _) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
        let (p3, _) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
        let (p4, _) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
        let h4 = UntypedHandle::from(p4);
        handle_remote.PassHandles(math_rec5.into_endpoint(), p2, p3, h4);

        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();
        math_remote5.Add(10, 20, math_response_closure!(count, 4, 37, quit));
        run_loop.run();
    }
    // We need to make sure the disconnect handlers are actually run to avoid
    // complaints about memory leaks.
    let run_loop_idle = RunLoop::new();
    run_loop_idle.run_until_idle();
}

#[gtest(RustBindingsAPI, TestAssociatedDisconnect)]
fn test_associated_disconnect() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (
        _remote,
        _receiver,
        assoc_impl,
        assoc_p_rec_1,
        assoc_p_rem_2,
        _assoc_p_rem_3,
        _assoc_p_rec_4,
    ) = init_associated_test();

    // 1. Test Remote-to-Receiver disconnection
    {
        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();

        let _math_receiver_1 =
            assoc_p_rec_1.bind_with_options(SaturatingMathService {}, None, Some(Box::new(quit)));

        // Drop the remote end, which is stored in assoc_impl.send_remote
        drop(assoc_impl.send_remote.lock().unwrap().take());

        run_loop.run();
    }

    // 2. Test Receiver-to-Remote disconnection
    {
        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();

        let _math_remote_2 = assoc_p_rem_2.bind_with_options(None, Some(Box::new(quit)));

        // Drop the receiver end, which is stored in assoc_impl.send_receiver
        drop(assoc_impl.send_receiver.lock().unwrap().take());

        run_loop.run();
    }
}

#[gtest(RustBindingsAPI, TestBadControlMessage)]
fn test_bad_control_message() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (bad_message_flag, _error_handler) = capture_bad_messages();

    let (handle0, handle1) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    let pending_receiver = PendingReceiver::<dyn MathService>::new(handle0);
    let _receiver = pending_receiver.bind(WrappingMathService {});

    // Send a bad control message on handle1 (wrong message name)
    let header = MessageHeader::new(
        u32::MAX, // CONTROL_INTERFACE_ID
        0,        // Wrong message name (should be 0xFFFFFFFE)
        MessageHeaderFlags::default(),
        0,
        0,
    );
    // An empty mojom struct: 8 bytes of struct header, no fields.
    let payload = vec![8, 0, 0, 0, 0, 0, 0, 0];
    let msg = MojomMessage {
        header,
        payload,
        handles: vec![],
        associated_ids: Default::default(),
        raw_message_handle: None,
    };
    let (serialized, handles) = msg.into_data();
    let raw_msg =
        system::message::WritableMessage::new_with_data(&serialized, handles).unwrap().into();
    handle1.write(raw_msg).unwrap();

    // Run the loop to process the message
    let run_loop = RunLoop::new();
    run_loop.run_until_idle();

    // Check that bad message was reported
    let reported = bad_message_flag.lock().unwrap().take();
    expect_true!(reported.is_some());
    expect_eq!(reported.unwrap(), "Control message has incorrect message ID");
}

/// A peer only sends a disconnect notification once per associated endpoint,
/// and only for endpoints that exist. Make sure we report notifications that
/// break those rules as bad messages.
#[gtest(RustBindingsAPI, TestBogusPeerClosedNotificationReportsBadMessage)]
fn test_bogus_peer_closed_notification_reports_bad_message() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (bad_message_flag, _error_handler) = capture_bad_messages();

    // Capture a genuine disconnect notification. The interface ID in it was
    // allocated by a remote, so it has the high bit set.
    let notification_bytes = {
        let (pending_remote, pending_receiver) =
            PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
        let mut remote = pending_remote.bind();
        let (math_remote, math_receiver) = PendingAssociatedRemote::<dyn MathService>::new_pair();
        remote.SendReceiver(math_receiver);
        // Dropping the half we kept tells the other side that it's gone.
        drop(math_remote);

        let endpoint = pending_receiver.into_endpoint();
        // The first message is the one carrying `math_receiver`.
        let _ = endpoint.read().unwrap();
        let raw_msg = endpoint.read().unwrap();
        raw_msg.read_bytes().unwrap().to_vec()
    };

    let write_notification = |endpoint: &system::message_pipe::MessageEndpoint| {
        let msg = system::message::WritableMessage::new_with_bytes(&notification_bytes).unwrap();
        endpoint.write(msg.into()).unwrap();
    };

    // Case 1: Send the notification to a remote. Remotes also allocate IDs with
    // the high bit set, so this is about an endpoint that we would have
    // allocated ourselves, but never did.
    {
        let (handle0, handle1) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
        let _remote = PendingRemote::<dyn MathService>::new(handle0).bind();

        write_notification(&handle1);
        RunLoop::new().run_until_idle();
        expect_true!(bad_message_flag.lock().unwrap().take().is_some());
    }

    // Case 2: Send the notification to a receiver, twice. The first one is
    // fine: the peer allocated the ID, and we just haven't heard about it yet.
    // The second one is a duplicate.
    {
        let (handle0, handle1) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
        let _receiver =
            PendingReceiver::<dyn MathService>::new(handle0).bind(SaturatingMathService {});

        write_notification(&handle1);
        RunLoop::new().run_until_idle();
        expect_eq!(bad_message_flag.lock().unwrap().take(), None);

        write_notification(&handle1);
        RunLoop::new().run_until_idle();
        expect_true!(bad_message_flag.lock().unwrap().take().is_some());
    }
}

/// Tests that we correctly report a bad message that is sent across a Rust
/// primary pipe to a C++ associated receiver.
#[gtest(RustBindingsAPI, TestBadMessageToCppAssociatedReceiver)]
fn test_bad_message_to_cpp_associated_receiver() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (bad_message_flag, _error_handler) = capture_bad_messages();

    {
        let (pending_remote, pending_receiver) =
            PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();

        let _primary_receiver = pending_receiver.bind(AssociatedSenderRustToCppImpl {});

        let mut remote = pending_remote.bind();
        let (math_rem, math_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
        remote.SendReceiver(math_rec);

        let mut math_remote = math_rem.bind();

        // Create a new nonsense message
        let header = MessageHeader::new(0, 9999, MessageHeaderFlags::default(), 0, 0);
        let msg = MojomMessage {
            header,
            payload: vec![0u8; 8],
            handles: vec![],
            associated_ids: Default::default(),
            raw_message_handle: None,
        };
        // Don't call this yourself! We're being bad here!
        math_remote.send_message_internal(msg, None);

        let run_loop = RunLoop::new();
        run_loop.run_until_idle();
    }

    let reported = bad_message_flag.lock().unwrap().take();
    expect_true!(reported.is_some());

    let run_loop_idle = RunLoop::new();
    run_loop_idle.run_until_idle();
}

/// Tests that we correctly report a bad message that is sent across a C++
/// primary pipe to a Rust associated receiver.
#[gtest(RustBindingsAPI, TestBadMessageToRustAssociatedReceiver)]
fn test_bad_message_to_rust_associated_receiver() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (bad_message_flag, _error_handler) = capture_bad_messages();

    {
        ffi::TestBadMessageToRustReceiver();

        let run_loop = RunLoop::new();
        run_loop.run_until_idle();
    }

    let reported = bad_message_flag.lock().unwrap().take();
    expect_true!(reported.is_some());
}

/// Serialize `params` and send it on the provided remote,
/// with the given `flags`. This lets us test incorrect flag
/// combinations.
fn send_request_with_flags<T: mojom_value_parser::MojomParse>(
    remote: &mut Remote<dyn MathService>,
    ordinal: u32,
    flags: MessageHeaderFlags,
    params: T,
) {
    let mojom_value_parser::SerializedData {
        bytes: payload, handles, interface_ids_offset, ..
    } = mojom_value_parser::serialize(params, &());
    let header = MessageHeader::new(0, ordinal, flags, 0, interface_ids_offset);
    // Don't call this yourself! We're being bad here!
    remote.send_message_internal(
        MojomMessage {
            header,
            payload,
            handles,
            associated_ids: Default::default(),
            raw_message_handle: None,
        },
        None,
    );
}

/// Installs a process error handler that records the most recent bad-message
/// report, and returns the slot it writes into along with the scoped guard.
fn capture_bad_messages(
) -> (Arc<Mutex<Option<String>>>, test_util::ScopedDefaultProcessErrorHandler) {
    let reported = Arc::new(Mutex::new(None::<String>));
    let reported_clone = reported.clone();
    let guard = test_util::set_default_process_error_handler(move |msg: &str| {
        *reported_clone.lock().unwrap() = Some(msg.to_string());
    });
    (reported, guard)
}

/// Make sure that we notice if we get a message
/// with incorrect response flags.
#[gtest(RustBindingsAPI, TestRequestMissingExpectsResponseFlag)]
fn test_request_missing_expects_response_flag() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (reported, _error_handler) = capture_bad_messages();

    let (pending_remote, pending_receiver) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let _receiver = pending_receiver.bind(WrappingMathService {});
    let mut remote = pending_remote.bind();

    // Missing response flag
    send_request_with_flags(
        &mut remote,
        0, // Corresponds to `Add`
        MessageHeaderFlags::default(),
        test_mojom::MathService_Add_Params { a: 1, b: 2 },
    );

    RunLoop::new().run_until_idle();

    expect_eq!(
        reported.lock().unwrap().take(),
        Some("Message flags do not match the method signature".to_string())
    );

    // Extraneous response flag
    send_request_with_flags(
        &mut remote,
        2, // `DoNothing`
        MessageHeaderFlags::EXPECTS_RESPONSE,
        test_mojom::MathService_DoNothing_Params {},
    );

    RunLoop::new().run_until_idle();

    expect_eq!(
        reported.lock().unwrap().take(),
        Some("Message flags do not match the method signature".to_string())
    );
}

/// Tests that we reject a message whose serialized interface ID array claims
/// to hold more IDs than the message has room for.
#[gtest(RustBindingsAPI, TestMalformedInterfaceIdArrayRejected)]
fn test_malformed_interface_id_array_rejected() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (bad_message_flag, _error_handler) = capture_bad_messages();

    let (handle0, handle1) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();

    let pending_receiver = PendingReceiver::<dyn MathService>::new(handle0);
    let _receiver = pending_receiver.bind(WrappingMathService {});

    // We have to construct and send the message manually
    // since we have too many checks in the regular machinery.

    // An empty struct, followed by an interface ID array header claiming 2^24
    // elements.
    let num_elements: u32 = 1 << 24;
    let num_bytes: u32 = 8 + 4 * num_elements;
    let mut payload = vec![8u8, 0, 0, 0, 0, 0, 0, 0];
    payload.extend(num_bytes.to_le_bytes());
    payload.extend(num_elements.to_le_bytes());

    // The ID array starts 8 bytes into the payload, just after the struct.
    let header = MessageHeader::new(0, 0, MessageHeaderFlags::default(), 0, 8);
    let msg = MojomMessage {
        header,
        payload,
        handles: vec![],
        associated_ids: Default::default(),
        raw_message_handle: None,
    };
    let (serialized, handles) = msg.into_data();
    let raw_msg =
        system::message::WritableMessage::new_with_data(&serialized, handles).unwrap().into();
    handle1.write(raw_msg).unwrap();

    let run_loop = RunLoop::new();
    run_loop.run_until_idle();

    let reported = bad_message_flag.lock().unwrap().take();
    expect_true!(reported.is_some());
    expect_eq!(reported.unwrap(), "Malformed message header");
}

// These types and functions provide us a way to set a disconnect handler for
// C++ remotes/receivers that will end up calling back into rust so we can
// easily track it. It stores a function that takes an integer so we can
// distinguish different remotes/receivers calling their DC handlers.
type DisconnectInfoCallback = Box<dyn Fn(i32) + Send>;
static CPP_DISCONNECT_CALLBACK: Mutex<Option<DisconnectInfoCallback>> = Mutex::new(None);

#[unsafe(no_mangle)]
pub extern "C" fn rust_on_cpp_associated_disconnect(handler_type: i32) {
    if let Some(cb) = CPP_DISCONNECT_CALLBACK.lock().unwrap().as_ref() {
        cb(handler_type);
    }
}

#[gtest(RustBindingsAPI, TestAssociatedDisconnectCpp)]
fn test_associated_disconnect_cpp() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });
    {
        // Set up the primary pipe
        let (pending_remote, pending_receiver) =
            PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();

        // Pass the primary receiver to C++
        ffi::CreateCppAssociatedSender(ScopedMessagePipeHandleWrapper::from_message_endpoint(
            pending_receiver.into_endpoint(),
        ));

        let mut remote = pending_remote.bind();

        // Test Rust to C++ disconnection
        // We create a pair, send the receiver to C++, and drop the remote in
        // Rust.
        {
            let (assoc_p_rem, assoc_p_rec) = PendingAssociatedRemote::new_pair();

            remote.SendReceiver(assoc_p_rec);

            let run_loop = RunLoop::new();
            let quit = run_loop.get_quit_closure();

            // Register the Rust callback for C++ disconnect
            *CPP_DISCONNECT_CALLBACK.lock().unwrap() = Some(Box::new(move |handler_type| {
                expect_eq!(handler_type, 2); // C++ PlusSevenMathService (type
                                             // 2) disconnected
                quit();
            }));

            // Drop the remote end on the Rust side
            drop(assoc_p_rem);

            // This loop won't terminate until the C++ DC callback executes
            run_loop.run();
        }

        // Reset the C++ callback state
        *CPP_DISCONNECT_CALLBACK.lock().unwrap() = None;

        // Same as above, but in the other direction
        {
            let (assoc_p_rem, assoc_p_rec) = PendingAssociatedRemote::new_pair();

            remote.SendRemote(assoc_p_rem);

            let run_loop = RunLoop::new();
            let quit = run_loop.get_quit_closure();

            let _math_receiver =
                assoc_p_rec.bind_with_options(SaturatingMathService {}, None, Some(Box::new(quit)));

            // Send a message that will drop the remote on the other side.
            remote.ClearActiveEndpoints();

            run_loop.run();
        }
    }

    // Make sure to clean up the self-owned receiver on the other side
    RunLoop::new().run_until_idle();
}

/// Create a new self-owned receiver which is associated with a C++
/// primary endpoint.
#[allow(non_snake_case)] // Only called from C++ via a cxx bridge
pub fn BindRustMathServiceReceiver(adapter: cxx::UniquePtr<CxxPendingAssociatedEndpoint>) {
    let pending_receiver = PendingAssociatedReceiver::<dyn MathService>::from_cpp(adapter);
    pending_receiver.bind_self_owned(SaturatingMathService {});
}

/// Create a new self-owned HandleService receiver which is associated with a
/// C++ primary endpoint, and binds h1 to a SaturatingMathService so that
/// messages can be sent over the passed message pipe to verify delivery.
#[allow(non_snake_case)] // Only called from C++ via a cxx bridge
pub fn BindRustHandleServiceReceiver(adapter: cxx::UniquePtr<CxxPendingAssociatedEndpoint>) {
    let pending_receiver = PendingAssociatedReceiver::<dyn HandleService>::from_cpp(adapter);
    pending_receiver.bind_self_owned(HandleServiceImpl {
        f: |h1, _h2, _h3, _h4| {
            PendingReceiver::<dyn MathService>::new(h1).bind_self_owned(SaturatingMathService {});
        },
    });
}

/// Create a new self-owned AssociatedSender receiver which is associated with a
/// C++ primary endpoint, and binds incoming math receivers to
/// SaturatingMathService.
#[allow(non_snake_case)] // Only called from C++ via a cxx bridge
pub fn BindRustAssociatedSenderReceiver(adapter: cxx::UniquePtr<CxxPendingAssociatedEndpoint>) {
    let pending_receiver = PendingAssociatedReceiver::<dyn AssociatedSender>::from_cpp(adapter);
    pending_receiver.bind_self_owned(AssociatedSenderInteropRustImpl {});
}

/// Ensure that we can attach a Rust associated interface endpoint to a primary
/// pipe endpoint in C++.
///
/// Overall strategy:
/// 1. Create the primary pair and send the receiver to C++ to be bound there.
/// 2. It's bound to a state object that calls back into Rust to create an
///    associated endpoint (`BindRustMathServiceReceiver`).
/// 3. We then request a remote in order to invoke that state object; the
///    corresponding receiver will be bound to the primary (C++) pipe.
/// 4. Finally, we send a message to make sure it all works properly.
///
/// We then perform steps (3) and (4) again, but invoking `SendReceiver` to
/// cover the case where C++ parses the receiver instead of serializing it.
///
/// Note that this test (and the ones after it) send Receivers and keep the
/// Remote in Rust. This is for convenience, so we don't have to do as much on
/// the C++ side. Pending remotes and receivers are the same type under the
/// hood, so we're not sacrificing coverage by doing so.
#[gtest(RustBindingsAPI, TestAssociatedInteropCppPrimaryReceiver)]
fn test_associated_interop_cpp_primary_receiver() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();

    let mut remote = pending_remote.bind();

    let receiver_wrapper =
        ScopedMessagePipeHandleWrapper::from_message_endpoint(pending_receiver.into_endpoint());

    ffi::CreateAssociatedSenderInteropTest(receiver_wrapper);

    // At this point, we've set up the primary pipe; the other end is now in
    // C++.

    let math_remote = Arc::new(Mutex::new(None));
    let math_remote_clone = math_remote.clone();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    remote.RequestRemote(move |pending_remote| {
        *math_remote_clone.lock().unwrap() = Some(pending_remote.bind());
        quit();
    });
    run_loop.run();

    let mut math_remote =
        math_remote.lock().unwrap().take().expect("Should have received PendingAssociatedRemote");

    // At this point, we've set up the associated interface on both sides. All
    // the stuff we want to test has already been done, we just want to make
    // sure it worked, so check that we can do some math.

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    math_remote.Add(100, 200, move |result| {
        assert_eq!(result, 300);
        quit();
    });
    run_loop.run();

    // Now we want to test that sending handles works, so set up another pair of
    // associated interfaces for `HandleService`.
    let handle_remote = Arc::new(Mutex::new(None));
    let handle_remote_clone = handle_remote.clone();
    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();
    remote.RequestHandleRemote(move |pending_remote| {
        *handle_remote_clone.lock().unwrap() = Some(pending_remote.bind());
        quit();
    });
    run_loop.run();
    let mut handle_remote =
        handle_remote.lock().unwrap().take().expect("Should have received PendingAssociatedRemote");

    let (math_rem, math_rec) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let mut math_remote = math_rem.bind();
    let (p2, _p3) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (p3, _p4) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (p4, _p5) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let h4 = UntypedHandle::from(p4);
    handle_remote.PassHandles(math_rec.into_endpoint(), p2, p3, h4);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();
    math_remote.Add(100, 200, move |result| {
        assert_eq!(result, 300);
        quit();
    });
    run_loop.run();

    // Now we do the same thing, but create the associated pair in Rust and
    // send one endpoint from here instead of having C++ provide them for us.
    let (pending_math_remote, pending_math_receiver) =
        PendingAssociatedRemote::<dyn MathService>::new_pair();

    remote.SendReceiver(pending_math_receiver);

    let mut math_remote2 = pending_math_remote.bind();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    math_remote2.Add(500, 300, move |result| {
        assert_eq!(result, 800);
        quit();
    });
    run_loop.run();

    // Test sending a HandleService associated receiver to C++:
    let (pending_handle_remote, pending_handle_receiver) =
        PendingAssociatedRemote::<dyn HandleService>::new_pair();
    remote.SendHandleReceiver(pending_handle_receiver);
    let mut handle_remote2 = pending_handle_remote.bind();

    let (math_rem2, math_rec2) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let mut math_remote2_handle = math_rem2.bind();
    let (p6, _p7) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (p7, _p8) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (p8, _p9) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let h8 = UntypedHandle::from(p8);
    handle_remote2.PassHandles(math_rec2.into_endpoint(), p6, p7, h8);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();
    math_remote2_handle.Add(500, 300, move |result| {
        assert_eq!(result, 800);
        quit();
    });
    run_loop.run();
}

/// This is similar to `TestAssociatedInteropCppPrimaryRemote`, but tests the
/// two cases where the C++ end of the pipe is the sending side. In order to
/// send an associated endpoint from Rust via a C++ pipe, we first need to
/// convert it into a form that can be serialized by C++, and which will
/// associate the other end with the Remote during the serialization process.
#[gtest(RustBindingsAPI, TestAssociatedInteropCppPrimaryRemote)]
fn test_associated_interop_cpp_primary_remote() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();

    let _receiver = pending_receiver.bind(AssociatedSenderInteropRustImpl {});

    let remote_wrapper =
        ScopedMessagePipeHandleWrapper::from_message_endpoint(pending_remote.into_endpoint());

    let mut cxx_remote = ffi::CreateAssociatedSenderTestRemote(remote_wrapper);

    // At this point, we've set up the primary pipe; _this_ end (the remote) is
    // managed by C++

    // Check that we can receive an associated endpoint via a C++ pipe.
    let cxx_pending_remote = cxx_remote.pin_mut().RequestRemote();
    let pending_math_remote1 =
        PendingAssociatedRemote::<dyn MathService>::from_cpp(cxx_pending_remote);
    let mut math_remote1 = pending_math_remote1.bind();

    // At this point, `math_remote_1` is a Rust associated remote that sends its
    // messages via `cxx_remote`.

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    // Call a one-way message to make sure we exercise that codepath.
    math_remote1.DoNothing();

    math_remote1.Add(100, 200, move |result| {
        assert_eq!(result, 300);
        quit();
    });
    run_loop.run();

    // Check that we can receive a HandleService associated endpoint via a C++
    // pipe.
    let cxx_pending_handle_remote = cxx_remote.pin_mut().RequestHandleRemote();
    let pending_handle_remote1 =
        PendingAssociatedRemote::<dyn HandleService>::from_cpp(cxx_pending_handle_remote);
    let mut handle_remote1 = pending_handle_remote1.bind();

    let (math_rem, math_rec) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let mut math_remote = math_rem.bind();
    let (p2, _p3) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (p3, _p4) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (p4, _p5) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let h4 = UntypedHandle::from(p4);
    handle_remote1.PassHandles(math_rec.into_endpoint(), p2, p3, h4);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();
    math_remote.Add(100, 200, move |result| {
        assert_eq!(result, 300);
        quit();
    });
    run_loop.run();

    // Check that we can send an associated endpoint via a C++ pipe.
    let (pending_math_remote2, pending_math_receiver2_cpp) =
        PendingAssociatedRemote::<dyn MathService>::new_pair_cpp();

    let mut math_remote2 = pending_math_remote2.bind();

    cxx_remote.pin_mut().SendReceiver(pending_math_receiver2_cpp);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    math_remote2.Add(500, 300, move |result| {
        assert_eq!(result, 800);
        quit();
    });
    run_loop.run();

    // Check that we can send a HandleService associated endpoint via a C++
    // pipe.
    let (pending_handle_remote2, pending_handle_receiver2_cpp) =
        PendingAssociatedRemote::<dyn HandleService>::new_pair_cpp();
    let mut handle_remote2 = pending_handle_remote2.bind();
    cxx_remote.pin_mut().SendHandleReceiver(pending_handle_receiver2_cpp);

    let (math_rem2, math_rec2) = PendingRemote::<dyn MathService>::new_pipe().unwrap();
    let mut math_remote2_handle = math_rem2.bind();
    let (p6, _p7) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (p7, _p8) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let (p8, _p9) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
    let h8 = UntypedHandle::from(p8);
    handle_remote2.PassHandles(math_rec2.into_endpoint(), p6, p7, h8);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();
    math_remote2_handle.Add(500, 300, move |result| {
        assert_eq!(result, 800);
        quit();
    });
    run_loop.run();
}

/// Every C++ endpoint on a given Rust router should share a single
/// `AssociatedGroupController`, since mojo sometimes compares controllers
/// rather than the pipes behind them.
#[gtest(RustBindingsAPI, TestGroupControllerIsShared)]
fn test_group_controller_is_shared() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();
    let state_object = AssociatedSenderImpl::new();
    let _primary_receiver = pending_receiver.bind(state_object.clone());

    // Send two associated receivers over the same pipe, taking each one back
    // out of the state object as it arrives. Note that we have to hold onto
    // the remote halves: dropping one would queue a disconnect notification
    // for an endpoint that nobody has bound, which blocks the second message.
    let (_first_remote, first_receiver) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    let (_second_remote, second_receiver) = PendingAssociatedRemote::<dyn MathService>::new_pair();

    primary_remote.SendReceiver(first_receiver);
    RunLoop::new().run_until_idle();
    let first = state_object
        .send_receiver
        .lock()
        .unwrap()
        .take()
        .expect("Should have received the first PendingAssociatedReceiver<MathService>");

    primary_remote.SendReceiver(second_receiver);
    RunLoop::new().run_until_idle();
    let second = state_object
        .send_receiver
        .lock()
        .unwrap()
        .take()
        .expect("Should have received the second PendingAssociatedReceiver<MathService>");

    assert!(ffi::HaveSameGroupController(first.into_cpp(), second.into_cpp()));
}

/// Ensure that we can attach a C++ associated endpoint to a primary pipe
/// endpoint in Rust.
///
/// Overall strategy:
/// 1. Create the primary pair in Rust; bind the receiver immediately, and send
///    the remote to C++.
/// 2. The receiver is bound to a state object that calls back into C++ to
///    create an associated endpoint (`AssociatedSenderRustToCppImpl`).
/// 3. Then we shift control of the test to C++. The C++ code will request a
///    remote in order to invoke that state object; the corresponding associated
///    receiver will be bound to the primary pipe.
/// 4. Once that's done, C++ will send a message to make sure it all works
///    properly.
///
/// We then perform steps (3) and (4) again, but invoking `SendReceiver` to
/// cover the case where Rust parses the receiver instead of serializing it.
#[gtest(RustBindingsAPI, TestAssociatedInteropRustPrimaryReceiver)]
fn test_associated_interop_rust_primary_receiver() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    {
        let (pending_remote, pending_receiver) =
            PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();

        let _primary_receiver = pending_receiver.bind(AssociatedSenderRustToCppImpl {});

        let remote_wrapper =
            ScopedMessagePipeHandleWrapper::from_message_endpoint(pending_remote.into_endpoint());

        let mut cxx_remote = ffi::CreateAssociatedSenderTestRemote(remote_wrapper);

        // The testing functions are defined in cpp/test_runners.cc

        // Case 1: C++ calls RequestRemote and tests it by sending a message
        ffi::TestRequestRemoteAndAddCppRemote(cxx_remote.pin_mut());

        // Case 2: As above, but C++ calls SendReceiver
        ffi::TestSendReceiverAndAddCppRemote(cxx_remote.pin_mut());

        // Case 3: C++ calls RequestHandleRemote and tests passing handles
        ffi::TestRequestHandleRemoteAndPassHandlesCppRemote(cxx_remote.pin_mut());

        // Case 4: C++ calls SendHandleReceiver and tests passing handles
        ffi::TestSendHandleReceiverAndPassHandlesCppRemote(cxx_remote.pin_mut());
    }

    let run_loop_idle = RunLoop::new();
    run_loop_idle.run_until_idle();
}

/// Similar to the above test, but in this case the remote is in Rust so C++
/// has to do conversions before sending its messages. The receiver is in C++
/// for convenience, so it doesn't need to do conversions on that side.
#[gtest(RustBindingsAPI, TestAssociatedInteropRustPrimaryRemote)]
fn test_associated_interop_rust_primary_remote() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();

    let primary_remote = pending_remote.bind();

    let receiver_wrapper =
        ScopedMessagePipeHandleWrapper::from_message_endpoint(pending_receiver.into_endpoint());

    // Bind the receiver in C++ to a standard AssociatedSender impl (which just
    // receives/creates endpoints as requested by the remote).
    ffi::CreateCppAssociatedSender(receiver_wrapper);

    // A RustAssociatedSender is just a thin wrapper around the remote so
    // that we can pass it across cxx, since cxx can't handle generics like
    // <dyn AssociatedSender>
    let mut rust_sender = RustAssociatedSender::new(primary_remote);

    // The testing functions are defined in cpp/test_runners.cc

    // Case 1: C++ creates an associated pair and sends the receiver to Rust
    ffi::TestSendReceiverAndAddRustRemote(&mut rust_sender);

    // Case 2: C++ requests an associated remote from Rust
    ffi::TestRequestRemoteAndAddRustRemote(&mut rust_sender);

    // Case 3: C++ creates an associated HandleService pair and sends the
    // receiver to Rust
    ffi::TestSendHandleReceiverAndPassHandlesRustRemote(&mut rust_sender);

    // Case 4: C++ requests an associated HandleService remote from Rust
    ffi::TestRequestHandleRemoteAndPassHandlesRustRemote(&mut rust_sender);
}

/// Tests disconnect event propagation when primary pipe is in Rust.
#[gtest(RustBindingsAPI, TestAssociatedDisconnectRust)]
fn test_associated_disconnect_rust() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();

    let mut primary_remote = pending_remote.bind();
    let state_object = AssociatedSenderImpl::new();
    let _primary_receiver = pending_receiver.bind(state_object.clone());

    // 1. Dropping C++ receiver triggers disconnect on Rust remote.
    {
        let (pending_math_remote, pending_math_receiver) =
            PendingAssociatedRemote::<dyn MathService>::new_pair();

        primary_remote.SendReceiver(pending_math_receiver);

        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();

        let disconnect_handler = Box::new(quit);

        let _math_remote = pending_math_remote.bind_with_options(None, Some(disconnect_handler));

        RunLoop::new().run_until_idle();

        let pending_math_receiver = state_object
            .send_receiver
            .lock()
            .unwrap()
            .take()
            .expect("Should have received PendingAssociatedReceiver");

        let cpp_adapter = pending_math_receiver.into_cpp();
        let cpp_service = ffi::CreatePlusSevenAssociatedReceiver(cpp_adapter);

        drop(cpp_service);

        // We know the handler ran if this run loop finishes.
        run_loop.run();
    }

    // 2. Dropping Rust remote triggers disconnect on C++ receiver.
    {
        *CPP_DISCONNECT_CALLBACK.lock().unwrap() = None;

        let (pending_math_remote, pending_math_receiver) =
            PendingAssociatedRemote::<dyn MathService>::new_pair();

        primary_remote.SendReceiver(pending_math_receiver);

        let math_remote = pending_math_remote.bind();

        RunLoop::new().run_until_idle();

        let pending_math_receiver = state_object
            .send_receiver
            .lock()
            .unwrap()
            .take()
            .expect("Should have received PendingAssociatedReceiver");

        let cpp_adapter = pending_math_receiver.into_cpp();
        let mut cpp_service = ffi::CreatePlusSevenAssociatedReceiver(cpp_adapter);

        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();
        *CPP_DISCONNECT_CALLBACK.lock().unwrap() = Some(Box::new(move |handler_type| {
            expect_eq!(handler_type, 2); // C++ PlusSevenMathService (type 2)
                                         // disconnected
            quit();
        }));

        ffi::SetPlusSevenDisconnectCallback(cpp_service.pin_mut(), 2);

        drop(math_remote);

        run_loop.run();

        // Reset the C++ callback state
        *CPP_DISCONNECT_CALLBACK.lock().unwrap() = None;
    }
}

/// When SendMessage fails on an associated endpoint, any associated
/// endpoints serialized into that message should be notified of peer closure.
#[gtest(RustBindingsAPI, TestFailedSendMessageNotifiesSerializedEndpoint)]
fn test_failed_send_message_notifies_serialized_endpoint() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();

    let (pending_math_remote, cpp_adapter) =
        PendingAssociatedRemote::<dyn MathService>::new_pair_cpp();

    // Sending pending_math_remote associates cpp_adapter with
    // RustAssociatedGroupController.
    primary_remote.SendRemote(pending_math_remote);

    // Drop the primary receiver so any subsequent message on this pipe fails.
    drop(pending_receiver);

    // In C++, sender->SendReceiver will fail to send, which should notify child
    // endpoints.
    ffi::TestFailedSendMessageNotifiesSerializedEndpoint(cpp_adapter);
}

/// Registering an already-registered interface ID should fail and
/// return null.
#[gtest(RustBindingsAPI, TestDuplicateInterfaceIdRejected)]
fn test_duplicate_interface_id_rejected() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, _pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();

    let (pending_math_remote, cpp_adapter) =
        PendingAssociatedRemote::<dyn MathService>::new_pair_cpp();

    // Associates cpp_adapter with RustAssociatedGroupController.
    primary_remote.SendRemote(pending_math_remote);

    let existing_id = cpp_adapter.GetInterfaceId();
    let duplicate_adapter = cpp_adapter.RegisterNewEndpoint(existing_id);
    assert!(
        duplicate_adapter.is_null(),
        "Registering an already-registered interface ID should return null."
    );
}

/// Similar to the previous test, but the duplicate interface ID comes in
/// a message rather than a direct call.
#[gtest(RustBindingsAPI, TestDuplicateInterfaceIdReportsBadMessage)]
fn test_duplicate_interface_id_reports_bad_message() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let (bad_message_flag, _error_handler) = capture_bad_messages();

    // Create a message with interface IDs, that we'll send multiple times
    let message_bytes = {
        // A short-lived pipe to create IDs on
        let (pending_remote, pending_receiver) =
            PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
        let mut remote = pending_remote.bind();
        let (math_receiver, _cpp_adapter) =
            PendingAssociatedReceiver::<dyn MathService>::new_pair_cpp();
        remote.SendReceiver(math_receiver);
        let raw_msg = pending_receiver.into_endpoint().read().unwrap();
        raw_msg.read_bytes().unwrap().to_vec()
    };

    // Sending the message twice, through a Rust receiver
    {
        let (handle0, handle1) = system::message_pipe::MessageEndpoint::create_pipe().unwrap();
        let _receiver = PendingReceiver::<dyn AssociatedSender>::new(handle0)
            .bind(AssociatedSenderRustToCppImpl {});

        let msg1 = system::message::WritableMessage::new_with_bytes(&message_bytes).unwrap().into();
        let msg2 = system::message::WritableMessage::new_with_bytes(&message_bytes).unwrap().into();
        handle1.write(msg1).unwrap();
        handle1.write(msg2).unwrap();

        RunLoop::new().run_until_idle();

        let reported = bad_message_flag.lock().unwrap().take();
        expect_true!(reported.is_some());
    }

    // Case 2: As above, but through a C++ associated interface.
    {
        let (pending_remote, pending_receiver) =
            PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
        let mut primary_remote = pending_remote.bind();
        let state_object = AssociatedSenderImpl::new();
        let _primary_receiver = pending_receiver.bind(state_object.clone());

        let (pending_sender_rem, pending_sender_rec) =
            PendingAssociatedRemote::<dyn AssociatedSender>::new_pair();

        primary_remote.SendAssociatedSender(pending_sender_rec);
        RunLoop::new().run_until_idle();

        let received_sender_rec = state_object
            .send_associated_sender
            .lock()
            .unwrap()
            .take()
            .expect("Should have received PendingAssociatedReceiver<AssociatedSender>");

        ffi::BindPlusSevenAssociatedSender(received_sender_rec.into_cpp());

        let mut sender_rem = pending_sender_rem.bind();

        let (payload_slice, header) = MessageHeader::deserialize(&message_bytes).unwrap();
        // Annoyingly necessary type conversions
        let msg1 = MojomMessage {
            header,
            payload: payload_slice.to_vec(),
            handles: vec![],
            associated_ids: Default::default(),
            raw_message_handle: None,
        };
        let msg2 = MojomMessage {
            header,
            payload: payload_slice.to_vec(),
            handles: vec![],
            associated_ids: Default::default(),
            raw_message_handle: None,
        };
        sender_rem.send_message_internal(msg1, None);
        sender_rem.send_message_internal(msg2, None);

        RunLoop::new().run_until_idle();

        let reported = bad_message_flag.lock().unwrap().take();
        expect_eq!(
            reported.as_deref(),
            Some("Failed to deserialize associated endpoint handles: duplicate or invalid interface ID")
        );
    }

    let run_loop_idle = RunLoop::new();
    run_loop_idle.run_until_idle();
}

/// SendMessage failing must perform all relevant cleanup on the C++ side
#[gtest(RustBindingsAPI, TestFailedSendMessageReturnsError)]
fn test_failed_send_message_returns_error() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();

    let (pending_math_remote, cpp_adapter) =
        PendingAssociatedRemote::<dyn MathService>::new_pair_cpp();

    primary_remote.SendRemote(pending_math_remote);

    // Drop the primary receiver so the pipe is broken.
    drop(pending_receiver);

    ffi::TestFailedSendMessageFails(cpp_adapter);
}

// Make sure we get disconnect notifications for associated endpoints
// if we fail to send a message containing their peer (thus dropping the peer).
#[gtest(RustBindingsAPI, TestFailedSendMessageNotifiesSerializedEndpointPureRust)]
fn test_failed_send_message_notifies_serialized_endpoint_pure_rust() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let (child_remote, child_receiver) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    let child_disconnected = Arc::new(Mutex::new(false));
    let child_disconnected_clone = child_disconnected.clone();
    let _child_remote = child_remote.bind_with_options(
        None,
        Some(Box::new(move || {
            *child_disconnected_clone.lock().unwrap() = true;
            quit();
        })),
    );

    // Drop the primary receiver so any subsequent message on this pipe fails.
    drop(pending_receiver);

    // Send child_receiver across primary_remote; writing will fail and
    // child_remote should be notified.
    primary_remote.SendReceiver(child_receiver);

    run_loop.run();

    assert!(*child_disconnected.lock().unwrap());
}

/// Same as above, but for an endpoint whose router lives in C++, so the send
/// goes through `InterfaceEndpointClientAdapter::SendMessage`. Here the send
/// fails because the endpoint itself is disconnected, rather than because the
/// whole pipe is broken.
#[gtest(RustBindingsAPI, TestFailedSendOnCppAdapterNotifiesSerializedEndpoint)]
fn test_failed_send_on_cpp_adapter_notifies_serialized_endpoint() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();

    // The peer of the primary pipe is a C++ `AssociatedSenderImpl`, whose
    // `SendAssociatedSender` implementation simply drops the receiver it's
    // given.
    ffi::CreateCppAssociatedSender(ScopedMessagePipeHandleWrapper::from_message_endpoint(
        pending_receiver.into_endpoint(),
    ));

    // Send one half of a C++-backed pair over the primary pipe, so that the
    // half we keep is a Rust endpoint driven by a C++
    // `InterfaceEndpointClientAdapter`.
    let (pending_sender_rem, pending_sender_rec_cpp) =
        PendingAssociatedRemote::<dyn AssociatedSender>::new_pair_cpp();
    let pending_sender_rec =
        PendingAssociatedReceiver::<dyn AssociatedSender>::from_cpp(pending_sender_rec_cpp);
    primary_remote.SendAssociatedSender(pending_sender_rec);

    let mut sender_rem = pending_sender_rem.bind();

    // Let the peer receive and drop its half, disconnecting `sender_rem`.
    RunLoop::new().run_until_idle();

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    let (child_remote, child_receiver) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    let child_disconnected = Arc::new(Mutex::new(false));
    let child_disconnected_clone = child_disconnected.clone();
    let _child_remote = child_remote.bind_with_options(
        None,
        Some(Box::new(move || {
            *child_disconnected_clone.lock().unwrap() = true;
            quit();
        })),
    );

    // The message can't be sent because the endpoint is disconnected, so
    // `child_receiver` will never arrive and `child_remote` should be told
    // that its peer is gone.
    sender_rem.SendReceiver(child_receiver);

    run_loop.run();

    assert!(*child_disconnected.lock().unwrap());
}

/// Tests that we can send nested associated endpoints through a primary Rust
/// pipe to an associated C++ receiver.
#[gtest(RustBindingsAPI, TestNestedAssociatedReceiverCpp)]
fn test_nested_associated_receiver_to_cpp() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    {
        let (pending_remote, pending_receiver) =
            PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
        let mut primary_remote = pending_remote.bind();
        let state_object = AssociatedSenderImpl::new();
        let _primary_receiver = pending_receiver.bind(state_object.clone());

        let (pending_sender_rem, pending_sender_rec) =
            PendingAssociatedRemote::<dyn AssociatedSender>::new_pair();

        primary_remote.SendAssociatedSender(pending_sender_rec);
        RunLoop::new().run_until_idle();

        let received_sender_rec = state_object
            .send_associated_sender
            .lock()
            .unwrap()
            .take()
            .expect("Should have received PendingAssociatedReceiver<AssociatedSender>");

        ffi::BindPlusSevenAssociatedSender(received_sender_rec.into_cpp());

        let mut sender_rem = pending_sender_rem.bind();

        let (math_rem, math_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
        let mut math_rem = math_rem.bind();

        sender_rem.SendReceiver(math_rec);

        let run_loop = RunLoop::new();
        let quit = run_loop.get_quit_closure();

        math_rem.Add(10, 20, move |res| {
            assert_eq!(res, 37); // PlusSevenMathService adds 7
            quit();
        });
        run_loop.run();
    }

    let run_loop_idle = RunLoop::new();
    run_loop_idle.run_until_idle();
}

/// Tests that we can send nested associated endpoints through a primary C++
/// receiver to an associated Rust receiver.
#[gtest(RustBindingsAPI, TestNestedAssociatedReceiverFromCppToRust)]
fn test_nested_associated_receiver_from_cpp_to_rust() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();

    // Bind the receiver as a C++ endpoint
    ffi::CreateAssociatedSenderInteropTest(ScopedMessagePipeHandleWrapper::from_message_endpoint(
        pending_receiver.into_endpoint(),
    ));

    let (pending_sender_rem, pending_sender_rec) =
        PendingAssociatedRemote::<dyn AssociatedSender>::new_pair();

    // Will result in a Rust self-owned receiver attached to the C++ endpoint
    primary_remote.SendAssociatedSender(pending_sender_rec);

    let mut sender_rem = pending_sender_rem.bind();

    let (math_rem, math_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    let mut math_rem = math_rem.bind();

    sender_rem.SendReceiver(math_rec);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    math_rem.Add(10, 20, move |res| {
        assert_eq!(res, 30);
        quit();
    });
    run_loop.run();
}

/// Tests sending an associated endpoint created via `new_pair_cpp()` over
/// an associated endpoint that is backed by a C++ router.
#[gtest(RustBindingsAPI, TestSendCppEndpointOverCppRouter)]
fn test_send_cpp_endpoint_over_cpp_router() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();

    ffi::CreateAssociatedSenderInteropTest(ScopedMessagePipeHandleWrapper::from_message_endpoint(
        pending_receiver.into_endpoint(),
    ));

    let (pending_sender_rem, pending_sender_rec_cpp) =
        PendingAssociatedRemote::<dyn AssociatedSender>::new_pair_cpp();
    let pending_sender_rec =
        PendingAssociatedReceiver::<dyn AssociatedSender>::from_cpp(pending_sender_rec_cpp);

    primary_remote.SendAssociatedSender(pending_sender_rec);

    let mut sender_rem = pending_sender_rem.bind();

    let (math_rem, math_rec_cpp) = PendingAssociatedRemote::<dyn MathService>::new_pair_cpp();
    let mut math_rem = math_rem.bind();
    let math_rec = PendingAssociatedReceiver::<dyn MathService>::from_cpp(math_rec_cpp);

    sender_rem.SendReceiver(math_rec);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    math_rem.Add(30, 40, move |res| {
        assert_eq!(res, 70);
        quit();
    });
    run_loop.run();
}

/// Test associated endpoints that are bound *before* they are associated
/// with a message pipe.
#[gtest(RustBindingsAPI, TestBindCppEndpointBeforeAssociating)]
fn test_bind_cpp_endpoint_before_associating() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_remote, pending_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_remote.bind();

    ffi::CreateAssociatedSenderInteropTest(ScopedMessagePipeHandleWrapper::from_message_endpoint(
        pending_receiver.into_endpoint(),
    ));

    let (pending_sender_rem, pending_sender_rec_cpp) =
        PendingAssociatedRemote::<dyn AssociatedSender>::new_pair_cpp();

    // Bind while the endpoint is still pending association.
    let mut sender_rem = pending_sender_rem.bind();

    // This does the actual association
    let pending_sender_rec =
        PendingAssociatedReceiver::<dyn AssociatedSender>::from_cpp(pending_sender_rec_cpp);
    primary_remote.SendAssociatedSender(pending_sender_rec);

    // Now send a message containing a nested associated endpoint.
    let (math_rem, math_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    let mut math_rem = math_rem.bind();

    sender_rem.SendReceiver(math_rec);

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();

    math_rem.Add(30, 40, move |res| {
        assert_eq!(res, 70);
        quit();
    });
    run_loop.run();
}

/// Verifies that an associated endpoint bound before association does not
/// report being associated.
#[gtest(RustBindingsAPI, TestIsAssociatedWhenBoundBeforeAssociating)]
fn test_is_associated_when_bound_before_associating() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();

    let mut adapter = cxx::UniquePtr::null();
    let mut peer = cxx::UniquePtr::null();
    bindings::cxx_associated_endpoint::ffi::CreatePairPendingAssociation(&mut adapter, &mut peer);

    expect_false!(ffi::AdapterIsAssociated(&adapter));

    // Bind the adapter before it is associated with a message pipe.
    bindings::for_testing::bind_cpp_adapter_for_testing(adapter.pin_mut());

    expect_false!(ffi::AdapterIsAssociated(&adapter));
}

/// Verifies that a Rust associated endpoint created via `new_pair_cpp()` does
/// not report `ready_for_messages()` until it is associated with a pipe, and
/// that messages flow normally through its serialized peer once it is.
#[gtest(RustBindingsAPI, TestReadyForMessagesWhenCreatedFromCppPair)]
fn test_ready_for_messages_when_created_from_cpp_pair() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();

    let (pending_primary_remote, pending_primary_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_primary_remote.bind();
    let state_object = AssociatedSenderImpl::new();
    let _primary_receiver = pending_primary_receiver.bind(state_object.clone());

    // 1. Test Remote created from C++ pair:
    let (pending_remote, pending_receiver_cpp) =
        PendingAssociatedRemote::<dyn MathService>::new_pair_cpp();
    expect_false!(pending_remote.ready_for_messages());

    let remote = pending_remote.bind();
    expect_false!(remote.ready_for_messages());

    // Associate by sending the peer across the primary pipe.
    let pending_receiver =
        PendingAssociatedReceiver::<dyn MathService>::from_cpp(pending_receiver_cpp);
    primary_remote.SendReceiver(pending_receiver);

    expect_true!(remote.ready_for_messages());

    // 2. Test Receiver created from C++ pair:
    let (pending_receiver, pending_remote_cpp) =
        PendingAssociatedReceiver::<dyn MathService>::new_pair_cpp();
    expect_false!(pending_receiver.ready_for_messages());

    let receiver = pending_receiver.bind(SaturatingMathService {});
    expect_false!(receiver.ready_for_messages());

    // Associate by sending the peer across the primary pipe.
    let pending_remote = PendingAssociatedRemote::<dyn MathService>::from_cpp(pending_remote_cpp);
    primary_remote.SendRemote(pending_remote);

    expect_true!(receiver.ready_for_messages());

    // The other side of the pipe should be able to use the remote we sent it,
    // and get responses back.
    RunLoop::new().run_until_idle();
    let mut sent_remote = state_object
        .send_remote
        .lock()
        .unwrap()
        .take()
        .expect("AssociatedSenderImpl should have received the remote");

    let run_loop = RunLoop::new();
    let quit = run_loop.get_quit_closure();
    sent_remote.Add(1, 2, move |res| {
        expect_eq!(res, 3);
        quit();
    });
    run_loop.run();
}

/// Verifies that sending an associated endpoint whose peer was already dropped
/// before serialization succeeds and notifies the receiving endpoint of peer
/// closure.
#[gtest(RustBindingsAPI, TestSendEndpointWithClosedPeer)]
fn test_send_endpoint_with_closed_peer() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_primary_remote, pending_primary_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_primary_remote.bind();
    let sender_impl = AssociatedSenderImpl::new();
    let _primary_receiver = pending_primary_receiver.bind(sender_impl.clone());

    // Helper to wait for the received PendingAssociatedReceiver, bind it with a
    // disconnect handler, and verify that the disconnect handler runs.
    let verify_received_disconnects = || {
        let run_loop = RunLoop::new();
        run_loop.run_until_idle();

        let received =
            sender_impl.send_receiver.lock().unwrap().take().expect(
                "Expected AssociatedSenderImpl to have received a PendingAssociatedReceiver",
            );

        let dc_loop = RunLoop::new();
        let quit = dc_loop.get_quit_closure();
        let _bound_receiver = received.bind_with_options(
            SaturatingMathService {},
            None,
            Some(Box::new(move || {
                quit();
            })),
        );
        dc_loop.run();
    };

    // 1. Pure Rust pair: peer dropped while still pending (unbound).
    let (pending_rem, pending_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    drop(pending_rem);
    primary_remote.SendReceiver(pending_rec);
    verify_received_disconnects();

    // 2. Pure Rust pair: peer bound with a disconnect handler, then dropped
    // before serialization. The dropped peer's disconnect handler should NOT
    // run.
    let (pending_rem, pending_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    let rem = pending_rem.bind_with_options(
        None,
        Some(Box::new(|| {
            panic!("Disconnect handler should not run for a locally dropped endpoint");
        })),
    );
    drop(rem);
    primary_remote.SendReceiver(pending_rec);
    verify_received_disconnects();

    // 3. C++ pair: peer dropped before sending across a Rust router
    let (pending_rem, pending_rec_cpp) = PendingAssociatedRemote::<dyn MathService>::new_pair_cpp();
    drop(pending_rem);
    let pending_rec = PendingAssociatedReceiver::<dyn MathService>::from_cpp(pending_rec_cpp);
    primary_remote.SendReceiver(pending_rec);
    verify_received_disconnects();

    // 4. C++ pair: peer dropped before sending across a C++ associated remote
    //    on a Rust primary pipe
    let (nested_sender_rec, nested_sender_rem_cpp) =
        PendingAssociatedReceiver::<dyn AssociatedSender>::new_pair_cpp();
    primary_remote.SendAssociatedSender(nested_sender_rec);
    {
        let run_loop = RunLoop::new();
        run_loop.run_until_idle();
    }
    let _nested_sender_receiver = sender_impl
        .send_associated_sender
        .lock()
        .unwrap()
        .take()
        .unwrap()
        .bind(sender_impl.clone());
    let mut nested_sender_rem =
        PendingAssociatedRemote::<dyn AssociatedSender>::from_cpp(nested_sender_rem_cpp).bind();

    let (pending_rem, pending_rec_cpp) = PendingAssociatedRemote::<dyn MathService>::new_pair_cpp();
    drop(pending_rem);
    let pending_rec = PendingAssociatedReceiver::<dyn MathService>::from_cpp(pending_rec_cpp);
    nested_sender_rem.SendReceiver(pending_rec);
    verify_received_disconnects();
}

/// Verifies that when an incoming message is dropped without being
/// deserialized (e.g. because its target endpoint was already closed), the
/// associated endpoints it carries are closed, and their peers notified.
#[gtest(RustBindingsAPI, TestDroppedIncomingMessageClosesAssociatedEndpoints)]
fn test_dropped_incoming_message_closes_associated_endpoints() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_primary_remote, pending_primary_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_primary_remote.bind();
    let sender_impl = AssociatedSenderImpl::new();
    let _primary_receiver = pending_primary_receiver.bind(sender_impl.clone());

    // Establish a nested `AssociatedSender` pair, but drop the receiver
    // rather than initializing it.
    let (nested_sender_rem, nested_sender_rec) =
        PendingAssociatedRemote::<dyn AssociatedSender>::new_pair();
    let mut nested_sender_rem = nested_sender_rem.bind();
    primary_remote.SendAssociatedSender(nested_sender_rec);
    RunLoop::new().run_until_idle();
    let received_nested_sender = sender_impl.send_associated_sender.lock().unwrap().take().unwrap();
    drop(received_nested_sender);

    // We haven't run a loop, so `nested_sender_rem` still thinks its receiver
    // is alive. Therefore, when we call `SendReceiver` later, the message will
    // be sent, but it will be dropped before deserialization on the other side.
    let (pending_rem, pending_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    let dc_loop = RunLoop::new();
    let _bound_rem =
        pending_rem.bind_with_options(None, Some(Box::new(dc_loop.get_quit_closure())));
    nested_sender_rem.SendReceiver(pending_rec);
    dc_loop.run();
    // The test will only terminate if the dc handler runs, which means that
    // `pending_rem` was notified of the disconnect.
}

/// Verifies that messages for an associated endpoint aren't dropped if they
/// arrive before the message carrying that endpoint has been deserialized.
#[gtest(RustBindingsAPI, TestMessageForUndeserializedEndpointIsDelivered)]
fn test_message_for_undeserialized_endpoint_is_delivered() {
    let _task_env = task_environment::ffi::CreateTaskEnvironment();
    let _error_handler = test_util::set_default_process_error_handler(|msg: &str| {
        panic!("Got a bad message: {}", msg)
    });

    let (pending_primary_remote, pending_primary_receiver) =
        PendingRemote::<dyn AssociatedSender>::new_pipe().unwrap();
    let mut primary_remote = pending_primary_remote.bind();
    let sender_impl = AssociatedSenderImpl::new();
    let _primary_receiver = pending_primary_receiver.bind(sender_impl.clone());

    // Establish an associated AssociatedSender channel, but don't bind the
    // receiving end yet, so that messages sent over it block the queue.
    let (nested_sender_rem, nested_sender_rec) =
        PendingAssociatedRemote::<dyn AssociatedSender>::new_pair();
    primary_remote.SendAssociatedSender(nested_sender_rec);
    RunLoop::new().run_until_idle();
    let nested_sender_rec = sender_impl.send_associated_sender.lock().unwrap().take().unwrap();

    // Send a receiver over the blocked channel, then immediately use its
    // remote. The second message is queued behind the first.
    let mut nested_sender_rem = nested_sender_rem.bind();
    let (math_rem, math_rec) = PendingAssociatedRemote::<dyn MathService>::new_pair();
    let mut math_rem = math_rem.bind();
    // This message is first in the queue, but can't be processed because
    // `nested_sender_rec` is still unbound.
    nested_sender_rem.SendReceiver(math_rec);
    let got_response = Arc::new(Mutex::new(false));
    let got_response_clone = got_response.clone();
    // This message is second in the queue.
    math_rem.Add(1, 2, move |res| {
        expect_eq!(res, 3);
        *got_response_clone.lock().unwrap() = true;
    });
    RunLoop::new().run_until_idle();

    // Binding the receiver unblocks the queue. The `SendReceiver` message is
    // _posted_ immediately, but won't be processed until later. When we get
    // to the `Add` message, it sees that `math_rec` is registered but unbound,
    // so the queue continues to block until the first message is fully
    // processed.
    let nested_sender_impl = AssociatedSenderImpl::new();
    let _nested_sender_receiver = nested_sender_rec.bind(nested_sender_impl.clone());
    RunLoop::new().run_until_idle();

    let _math_receiver = nested_sender_impl
        .send_receiver
        .lock()
        .unwrap()
        .take()
        .expect("Nested sender should have received the receiver")
        .bind(SaturatingMathService {});
    RunLoop::new().run_until_idle();

    expect_true!(*got_response.lock().unwrap());
}
