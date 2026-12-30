// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cronet/android/test/test_upload_data_stream_handler.h"

#include <jni.h>
#include <stddef.h>

#include <string>
#include <utility>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "components/cronet/android/test/cronet_test_util.h"
#include "net/base/net_errors.h"
#include "net/log/net_log_with_source.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/cronet/android/cronet_test_apk_jni/TestUploadDataStreamHandler_jni.h"

using jni_zero::JavaRef;

namespace cronet {

static const size_t kReadBufferSize = 32768;

TestUploadDataStreamHandler::TestUploadDataStreamHandler(
    std::unique_ptr<net::UploadDataStream> upload_data_stream,
    JavaRef<JTestUploadDataStreamHandler> jtest_upload_data_stream_handler,
    int64_t jcontext_adapter)
    : init_callback_invoked_(false),
      read_callback_invoked_(false),
      bytes_read_(0),
      network_thread_(TestUtil::GetTaskRunner(jcontext_adapter)) {
  upload_data_stream_ = std::move(upload_data_stream);
  jtest_upload_data_stream_handler_.Reset(jtest_upload_data_stream_handler);
}

TestUploadDataStreamHandler::~TestUploadDataStreamHandler() {
}

void TestUploadDataStreamHandler::Destroy() {
  DCHECK(!network_thread_->BelongsToCurrentThread());
  network_thread_->DeleteSoon(FROM_HERE, this);
}

void TestUploadDataStreamHandler::OnInitCompleted(int res) {
  DCHECK(network_thread_->BelongsToCurrentThread());
  init_callback_invoked_ = true;
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jtest_upload_data_stream_handler_->onInitCompleted(env, res);
}

void TestUploadDataStreamHandler::OnReadCompleted(int res) {
  DCHECK(network_thread_->BelongsToCurrentThread());
  read_callback_invoked_ = true;
  bytes_read_ = res;
  NotifyJavaReadCompleted();
}

void TestUploadDataStreamHandler::Init() {
  DCHECK(!network_thread_->BelongsToCurrentThread());
  network_thread_->PostTask(
      FROM_HERE,
      base::BindOnce(&TestUploadDataStreamHandler::InitOnNetworkThread,
                     base::Unretained(this)));
}

void TestUploadDataStreamHandler::Read() {
  DCHECK(!network_thread_->BelongsToCurrentThread());
  network_thread_->PostTask(
      FROM_HERE,
      base::BindOnce(&TestUploadDataStreamHandler::ReadOnNetworkThread,
                     base::Unretained(this)));
}

void TestUploadDataStreamHandler::Reset() {
  DCHECK(!network_thread_->BelongsToCurrentThread());
  network_thread_->PostTask(
      FROM_HERE,
      base::BindOnce(&TestUploadDataStreamHandler::ResetOnNetworkThread,
                     base::Unretained(this)));
}

void TestUploadDataStreamHandler::CheckInitCallbackNotInvoked() {
  DCHECK(!network_thread_->BelongsToCurrentThread());
  network_thread_->PostTask(
      FROM_HERE, base::BindOnce(&TestUploadDataStreamHandler::
                                    CheckInitCallbackNotInvokedOnNetworkThread,
                                base::Unretained(this)));
}

void TestUploadDataStreamHandler::CheckReadCallbackNotInvoked() {
  DCHECK(!network_thread_->BelongsToCurrentThread());
  network_thread_->PostTask(
      FROM_HERE, base::BindOnce(&TestUploadDataStreamHandler::
                                    CheckReadCallbackNotInvokedOnNetworkThread,
                                base::Unretained(this)));
}

void TestUploadDataStreamHandler::InitOnNetworkThread() {
  DCHECK(network_thread_->BelongsToCurrentThread());
  init_callback_invoked_ = false;
  read_buffer_ = nullptr;
  bytes_read_ = 0;
  int res = upload_data_stream_->Init(
      base::BindOnce(&TestUploadDataStreamHandler::OnInitCompleted,
                     base::Unretained(this)),
      net::NetLogWithSource());
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jtest_upload_data_stream_handler_->onInitCalled(env, res);

  if (res == net::OK) {
    jtest_upload_data_stream_handler_->onInitCompleted(env, res);
  }
}

void TestUploadDataStreamHandler::ReadOnNetworkThread() {
  DCHECK(network_thread_->BelongsToCurrentThread());
  read_callback_invoked_ = false;
  if (!read_buffer_.get())
    read_buffer_ = base::MakeRefCounted<net::IOBufferWithSize>(kReadBufferSize);

  int bytes_read = upload_data_stream_->Read(
      read_buffer_.get(), kReadBufferSize,
      base::BindOnce(&TestUploadDataStreamHandler::OnReadCompleted,
                     base::Unretained(this)));
  if (bytes_read == net::OK) {
    bytes_read_ = bytes_read;
    NotifyJavaReadCompleted();
  }
}

void TestUploadDataStreamHandler::ResetOnNetworkThread() {
  DCHECK(network_thread_->BelongsToCurrentThread());
  read_buffer_ = nullptr;
  bytes_read_ = 0;
  upload_data_stream_->Reset();
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jtest_upload_data_stream_handler_->onResetCompleted(env);
}

void TestUploadDataStreamHandler::CheckInitCallbackNotInvokedOnNetworkThread() {
  DCHECK(network_thread_->BelongsToCurrentThread());
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jtest_upload_data_stream_handler_->onCheckInitCallbackNotInvoked(
      env, !init_callback_invoked_);
}

void TestUploadDataStreamHandler::CheckReadCallbackNotInvokedOnNetworkThread() {
  DCHECK(network_thread_->BelongsToCurrentThread());
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jtest_upload_data_stream_handler_->onCheckReadCallbackNotInvoked(
      env, !read_callback_invoked_);
}

void TestUploadDataStreamHandler::NotifyJavaReadCompleted() {
  DCHECK(network_thread_->BelongsToCurrentThread());
  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::string data_read = "";
  if (read_buffer_.get() && bytes_read_ > 0)
    data_read = std::string(read_buffer_->data(), bytes_read_);
  jtest_upload_data_stream_handler_->onReadCompleted(env, bytes_read_,
                                                     data_read);
}

static int64_t
JNI_TestUploadDataStreamHandler_CreateTestUploadDataStreamHandler(
    JavaRef<JTestUploadDataStreamHandler> jtest_upload_data_stream_handler,
    int64_t jupload_data_stream,
    int64_t jcontext_adapter) {
  std::unique_ptr<net::UploadDataStream> upload_data_stream(
      reinterpret_cast<net::UploadDataStream*>(jupload_data_stream));
  TestUploadDataStreamHandler* handler = new TestUploadDataStreamHandler(
      std::move(upload_data_stream), jtest_upload_data_stream_handler,
      jcontext_adapter);
  return reinterpret_cast<int64_t>(handler);
}

}  // namespace cronet

DEFINE_JNI(TestUploadDataStreamHandler)
