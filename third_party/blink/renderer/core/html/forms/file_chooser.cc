/*
 * Copyright (C) 2007, 2008 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Computer, Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/html/forms/file_chooser.h"

#include <utility>

#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/file_path_conversion.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/page/chrome_client_impl.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/agent_group_scheduler.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

using mojom::blink::FileChooserFileInfo;
using mojom::blink::FileChooserFileInfoPtr;
using mojom::blink::NativeFileInfo;

FileChooserClient::~FileChooserClient() = default;

void FileChooserClient::Trace(Visitor* visitor) const {
  visitor->Trace(chooser_);
  PopupOpeningObserver::Trace(visitor);
}

FileChooser* FileChooserClient::NewFileChooser(
    const mojom::blink::FileChooserParams& params) {
  if (chooser_)
    chooser_->DisconnectClient();

  chooser_ = MakeGarbageCollected<FileChooser>(this, params);
  return chooser_.Get();
}

void FileChooserClient::DisconnectFileChooser() {
  DCHECK(HasConnectedFileChooser());
  chooser_->DisconnectClient();
}

FileChooser::FileChooser(FileChooserClient* client,
                         const mojom::blink::FileChooserParams& params)
    : client_(client), params_(params.Clone()) {}

FileChooser::~FileChooser() = default;

void FileChooser::Trace(Visitor* visitor) const {
  visitor->Trace(client_);
  visitor->Trace(chrome_client_impl_);
  visitor->Trace(file_chooser_);
}

bool FileChooser::OpenFileChooser(ChromeClientImpl& chrome_client_impl) {
  LocalFrame* frame = FrameOrNull();
  if (!frame || !frame->GetPage()) {
    return false;
  }
  chrome_client_impl_ = &chrome_client_impl;
  // Use the AgentGroupScheduler's default task runner rather than a
  // frame-scoped task runner so that if `frame` is detached before the chooser
  // closes, the browser response/disconnect still fires `DidCloseChooser()` and
  // unblocks `ChromeClientImpl::file_chooser_queue_`.
  frame->GetBrowserInterfaceBroker().GetInterface(
      file_chooser_.BindNewPipeAndPassReceiver(
          frame->GetPage()->GetAgentGroupScheduler().DefaultTaskRunner()));
  file_chooser_.set_disconnect_handler(
      blink::BindOnce(&FileChooser::DidCloseChooser, WrapWeakPersistent(this)));
  file_chooser_->OpenFileChooser(
      params_.Clone(),
      blink::BindOnce(&FileChooser::DidChooseFiles, WrapWeakPersistent(this)));
  chrome_client_impl.RegisterPopupOpeningObserver(client_);
  return true;
}

void FileChooser::EnumerateChosenDirectory() {
  DCHECK_EQ(params_->selected_files.size(), 1u);
  LocalFrame* frame = FrameOrNull();
  if (!frame || !frame->GetPage() || !frame->DomWindow() ||
      frame->DomWindow()->IsContextDestroyed()) {
    return;
  }
  DCHECK(!chrome_client_impl_);
  // Unlike OpenFileChooser(), EnumerateChosenDirectory() is not retained by
  // ChromeClientImpl::file_chooser_queue_. Bind `file_chooser_` to the
  // ExecutionContext so ContextDestroyed() resets it if the frame is detached,
  // and bind `WrapPersistent(this)` so a detached <input> survives GC until
  // enumeration finishes.
  file_chooser_ = HeapMojoRemote<mojom::blink::FileChooser>(frame->DomWindow());
  frame->GetBrowserInterfaceBroker().GetInterface(
      file_chooser_.BindNewPipeAndPassReceiver(
          frame->GetTaskRunner(TaskType::kUserInteraction)));
  file_chooser_.set_disconnect_handler(
      blink::BindOnce(&FileChooser::DidCloseChooser, WrapPersistent(this)));
  file_chooser_->EnumerateChosenDirectory(
      std::move(params_->selected_files[0]),
      blink::BindOnce(&FileChooser::DidChooseFiles, WrapPersistent(this)));
}

void FileChooser::ChromeDestroyed() {
  file_chooser_.reset();
  chrome_client_impl_ = nullptr;
  client_ = nullptr;
}

void FileChooser::DidChooseFiles(mojom::blink::FileChooserResultPtr result) {
  // Close the single-response remote before synchronous event dispatch so a
  // nested message loop cannot invoke the disconnect handler mid-dispatch.
  file_chooser_.reset();
  if (client_) {
    if (result) {
      client_->FilesChosen(std::move(result->files), result->base_directory);
    } else if (RuntimeEnabledFeatures::FilePickerEventsFixEnabled()) {
      client_->FileChooserCanceled();
    } else {
      client_->FilesChosen(FileChooserFileInfoList(), base::FilePath());
    }
  }
  DidCloseChooser();
}

void FileChooser::DidCloseChooser() {
  // Close the remote explicitly to avoid this function to be called again as a
  // disconnect handler.
  file_chooser_.reset();

  // Some cleanup for OpenFileChooser() path.
  if (chrome_client_impl_) {
    ChromeClientImpl* chrome_client_impl = chrome_client_impl_.Release();
    chrome_client_impl->DidCompleteFileChooser(*this);
    if (client_)
      chrome_client_impl->UnregisterPopupOpeningObserver(client_);
  }

  if (client_)
    client_->DisconnectFileChooser();
}

FileChooserFileInfoPtr CreateFileChooserFileInfoNative(
    const String& path,
    const String& display_name,
    const Vector<String>& base_subdirs) {
  return FileChooserFileInfo::NewNativeFile(
      NativeFileInfo::New(StringToFilePath(path), display_name, base_subdirs));
}

FileChooserFileInfoPtr CreateFileChooserFileInfoFileSystem(
    const KURL& url,
    base::Time modification_time,
    int64_t length) {
  return FileChooserFileInfo::NewFileSystem(
      mojom::blink::FileSystemFileInfo::New(url, modification_time, length));
}

}  // namespace blink
