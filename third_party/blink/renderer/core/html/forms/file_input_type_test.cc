// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/forms/file_input_type.h"

#include "base/run_loop.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/clipboard/data_object.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/fileapi/file_list.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/mock_file_chooser.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input_type_names.h"
#include "third_party/blink/renderer/core/loader/empty_clients.h"
#include "third_party/blink/renderer/core/page/drag_data.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/testing/wait_for_event.h"
#include "third_party/blink/renderer/platform/file_metadata.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/date_math.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

class MockEventListener final : public NativeEventListener {
 public:
  bool invoked = false;
  void Invoke(ExecutionContext*, Event*) override { invoked = true; }
  void ClearInvoked() { invoked = false; }
};

class OnceActionEventListener final : public NativeEventListener {
 public:
  explicit OnceActionEventListener(base::OnceClosure action)
      : action_(std::move(action)) {}

  void Invoke(ExecutionContext*, Event*) override {
    if (action_) {
      std::move(action_).Run();
    }
  }

 private:
  base::OnceClosure action_;
};

class WebKitDirectoryChromeClient : public EmptyChromeClient {
 public:
  void RegisterPopupOpeningObserver(PopupOpeningObserver*) override {
    NOTREACHED() << "RegisterPopupOpeningObserver should not be called.";
  }
  void UnregisterPopupOpeningObserver(PopupOpeningObserver*) override {
    NOTREACHED() << "UnregisterPopupOpeningObserver should not be called.";
  }
};

}  // namespace

TEST(FileInputTypeTest, createFileList) {
  test::TaskEnvironment task_environment;
  FileChooserFileInfoList files;

  // Native file.
  files.push_back(CreateFileChooserFileInfoNative("/native/path/native-file",
                                                  "display-name"));

  // Non-native file.
  KURL url("filesystem:http://example.com/isolated/hash/non-native-file");
  files.push_back(CreateFileChooserFileInfoFileSystem(
      url,
      base::Time::FromMillisecondsSinceUnixEpoch(
          base::Time::kMillisecondsPerDay + 3),
      64));

  ScopedNullExecutionContext execution_context;
  FileList* list = FileInputType::CreateFileList(
      execution_context.GetExecutionContext(), files, base::FilePath());
  ASSERT_TRUE(list);
  ASSERT_EQ(2u, list->length());

  EXPECT_EQ("/native/path/native-file", list->item(0)->GetPath());
  EXPECT_EQ("display-name", list->item(0)->name());
  EXPECT_TRUE(list->item(0)->FileSystemURL().IsEmpty());

  EXPECT_TRUE(list->item(1)->GetPath().empty());
  EXPECT_EQ("non-native-file", list->item(1)->name());
  EXPECT_EQ(url, list->item(1)->FileSystemURL());
  EXPECT_EQ(64u, list->item(1)->size());
  EXPECT_EQ(base::Time::kMillisecondsPerDay + 3, list->item(1)->lastModified());
}

#if BUILDFLAG(IS_ANDROID)
TEST(FileInputTypeTest, createFileListContentUri) {
  test::TaskEnvironment task_environment;

  for (const bool virtual_document_path : {false, true}) {
    const std::string_view base_dir = virtual_document_path
                                          ? "/SAF/authority/tree/id-base"
                                          : "content://authority/id-base";
    const String path = virtual_document_path
                            ? "/SAF/authority/tree/id-base/123"
                            : "content://authority/id-123";

    FileChooserFileInfoList files;

    files.push_back(CreateFileChooserFileInfoNative(
        path, "display-name", Vector<String>({"base", "subdir"})));

    ScopedNullExecutionContext execution_context;
    FileList* list =
        FileInputType::CreateFileList(execution_context.GetExecutionContext(),
                                      files, base::FilePath(base_dir));
    ASSERT_TRUE(list);
    ASSERT_EQ(1u, list->length());

    EXPECT_EQ(path, list->item(0)->GetPath());
    EXPECT_EQ("display-name", list->item(0)->name());
    EXPECT_EQ("base/subdir/display-name", list->item(0)->webkitRelativePath());
    EXPECT_TRUE(list->item(0)->FileSystemURL().IsEmpty());
  }
}
#endif

TEST(FileInputTypeTest, ignoreDroppedNonNativeFiles) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);

  DataObject* native_file_raw_drag_data = DataObject::Create();
  const DragData native_file_drag_data(native_file_raw_drag_data, gfx::PointF(),
                                       gfx::PointF(), kDragOperationCopy,
                                       false);
  native_file_drag_data.PlatformData()->Add(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/native/path"));
  native_file_drag_data.PlatformData()->SetFilesystemId("fileSystemId");
  file_input->ReceiveDroppedFiles(&native_file_drag_data);
  EXPECT_EQ("fileSystemId", file_input->DroppedFileSystemId());
  ASSERT_EQ(1u, file_input->Files()->length());
  EXPECT_EQ(String("/native/path"), file_input->Files()->item(0)->GetPath());

  DataObject* non_native_file_raw_drag_data = DataObject::Create();
  const DragData non_native_file_drag_data(non_native_file_raw_drag_data,
                                           gfx::PointF(), gfx::PointF(),
                                           kDragOperationCopy, false);
  FileMetadata metadata;
  metadata.length = 1234;
  const KURL url("filesystem:http://example.com/isolated/hash/non-native-file");
  non_native_file_drag_data.PlatformData()->Add(File::CreateForFileSystemFile(
      url, metadata, File::kIsUserVisible, BlobDataHandle::Create()));
  non_native_file_drag_data.PlatformData()->SetFilesystemId("fileSystemId");
  file_input->ReceiveDroppedFiles(&non_native_file_drag_data);
  // Dropping non-native files should not change the existing files.
  EXPECT_EQ("fileSystemId", file_input->DroppedFileSystemId());
  ASSERT_EQ(1u, file_input->Files()->length());
  EXPECT_EQ(String("/native/path"), file_input->Files()->item(0)->GetPath());
}

TEST(FileInputTypeTest, DroppedFilesKeepTheirDisplayNames) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  input->SetBooleanAttribute(html_names::kMultipleAttr, true);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);

  const String content_uri =
      "content://com.android.providers.downloads.documents/document/msf%3A35";
  DataObject* data_object = DataObject::Create();
  data_object->AddFilename(&execution_context.GetExecutionContext(),
                           content_uri, "image.png", String());
  data_object->AddFilename(&execution_context.GetExecutionContext(),
                           "/native/path/file.txt", String(), String());
  data_object->SetFilesystemId("fileSystemId");
  const DragData drag_data(data_object, gfx::PointF(), gfx::PointF(),
                           kDragOperationCopy, false);
  ASSERT_TRUE(file_input->ReceiveDroppedFiles(&drag_data));

  ASSERT_EQ(2u, file_input->Files()->length());
  EXPECT_EQ(content_uri, file_input->Files()->item(0)->GetPath());
  EXPECT_EQ("image.png", file_input->Files()->item(0)->name());
  EXPECT_EQ("/native/path/file.txt", file_input->Files()->item(1)->GetPath());
  EXPECT_EQ("file.txt", file_input->Files()->item(1)->name());

  input->SetBooleanAttribute(html_names::kMultipleAttr, false);
  ASSERT_TRUE(file_input->ReceiveDroppedFiles(&drag_data));
  ASSERT_EQ(1u, file_input->Files()->length());
  EXPECT_EQ("image.png", file_input->Files()->item(0)->name());
}

TEST(FileInputTypeTest, DroppedFilesNamedByPathWithoutDisplayNameFeature) {
  test::TaskEnvironment task_environment;
  ScopedFileInputDropUsesDisplayNameForTest feature(false);
  ScopedNullExecutionContext execution_context;
  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);

  DataObject* data_object = DataObject::Create();
  data_object->AddFilename(&execution_context.GetExecutionContext(),
                           "content://authority/document/msf%3A35", "image.png",
                           String());
  data_object->SetFilesystemId("fileSystemId");
  const DragData drag_data(data_object, gfx::PointF(), gfx::PointF(),
                           kDragOperationCopy, false);
  ASSERT_TRUE(file_input->ReceiveDroppedFiles(&drag_data));

  ASSERT_EQ(1u, file_input->Files()->length());
  EXPECT_EQ("msf%3A35", file_input->Files()->item(0)->name());
}

TEST(FileInputTypeTest, setFilesFromPaths) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);
  Vector<String> paths;
  paths.push_back("/native/path");
  paths.push_back("/native/path2");
  file_input->SetFilesFromPaths(paths);
  ASSERT_EQ(1u, file_input->Files()->length());
  EXPECT_EQ(String("/native/path"), file_input->Files()->item(0)->GetPath());

  // Try to upload multiple files without multipleAttr
  paths.clear();
  paths.push_back("/native/path1");
  paths.push_back("/native/path2");
  file_input->SetFilesFromPaths(paths);
  ASSERT_EQ(1u, file_input->Files()->length());
  EXPECT_EQ(String("/native/path1"), file_input->Files()->item(0)->GetPath());

  // Try to upload multiple files with multipleAttr
  input->SetBooleanAttribute(html_names::kMultipleAttr, true);
  paths.clear();
  paths.push_back("/native/real/path1");
  paths.push_back("/native/real/path2");
  file_input->SetFilesFromPaths(paths);
  ASSERT_EQ(2u, file_input->Files()->length());
  EXPECT_EQ(String("/native/real/path1"),
            file_input->Files()->item(0)->GetPath());
  EXPECT_EQ(String("/native/real/path2"),
            file_input->Files()->item(1)->GetPath());
}

TEST(FileInputTypeTest, DropTouchesNoPopupOpeningObserver) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  auto* chrome_client = MakeGarbageCollected<WebKitDirectoryChromeClient>();
  auto page_holder =
      std::make_unique<DummyPageHolder>(gfx::Size(), chrome_client);
  Document& doc = page_holder->GetDocument();

  doc.body()->SetInnerHTMLWithoutTrustedTypes(
      "<input type=file webkitdirectory>");
  auto& input = *To<HTMLInputElement>(doc.body()->firstChild());

  base::RunLoop run_loop;
  MockFileChooser chooser(doc.GetFrame()->GetBrowserInterfaceBroker(),
                          run_loop.QuitClosure());
  DragData drag_data(DataObject::Create(), gfx::PointF(), gfx::PointF(),
                     kDragOperationCopy, false);
  drag_data.PlatformData()->Add(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/foo/bar"));
  input.ReceiveDroppedFiles(&drag_data);
  run_loop.Run();

  chooser.ResponseOnOpenFileChooser(FileChooserFileInfoList());

  // The test passes if WebKitDirectoryChromeClient::
  // UnregisterPopupOpeningObserver() was not called.
}

TEST(FileInputTypeTest, BeforePseudoCrash) {
  test::TaskEnvironment task_environment;
  std::unique_ptr<DummyPageHolder> page_holder =
      std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
  Document& doc = page_holder->GetDocument();
  doc.documentElement()->SetInnerHTMLWithoutTrustedTypes(R"HTML(
<style>
.c6 {
  zoom: 0.01;
}

.c6::first-letter {
  position: fixed;
  border-style: groove;
}

.c6::before {
  content: 'c6';
}

.c7 {
  zoom: 0.1;
}

.c7::first-letter {
  position: fixed;
  border-style: groove;
}

.c7::before {
  content: 'c7';
}

</style>
<input type=file class=c6>
<input type=file class=c7>
)HTML");
  doc.View()->UpdateAllLifecyclePhasesForTest();
  // The test passes if no CHECK failures and no null pointer dereferences.
}

TEST(FileInputTypeTest, ChangeTypeDuringOpeningFileChooser) {
  test::TaskEnvironment task_environment;
  // We use WebViewHelper instead of DummyPageHolder, in order to use
  // ChromeClientImpl.
  frame_test_helpers::WebViewHelper helper;
  helper.Initialize();
  LocalFrame* frame = helper.LocalMainFrame()->GetFrame();

  Document& doc = *frame->GetDocument();
  doc.body()->SetInnerHTMLWithoutTrustedTypes("<input type=file>");
  auto& input = *To<HTMLInputElement>(doc.body()->firstChild());

  base::RunLoop run_loop;
  MockFileChooser chooser(frame->GetBrowserInterfaceBroker(),
                          run_loop.QuitClosure());

  // Calls MockFileChooser::OpenFileChooser().
  LocalFrame::NotifyUserActivation(
      frame, mojom::blink::UserActivationNotificationType::kInteraction);
  input.click();
  run_loop.Run();

  input.setType(input_type_names::kColor);

  FileChooserFileInfoList list;
  list.push_back(CreateFileChooserFileInfoNative("/path/to/file.txt", ""));
  chooser.ResponseOnOpenFileChooser(std::move(list));

  // Receiving a FileChooser response should not alter a shadow tree
  // for another type.
  EXPECT_TRUE(IsA<HTMLElement>(
      input.EnsureShadowSubtree()->firstChild()->firstChild()));
}

// Tests selecting same file twice should fire cancel event second time.
TEST(FileInputTypeTest, SetFilesFireCorrectEventsForSameFile) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;

  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);
  auto* listener_change = MakeGarbageCollected<MockEventListener>();
  auto* listener_cancel = MakeGarbageCollected<MockEventListener>();
  input->addEventListener(event_type_names::kChange, listener_change);
  input->addEventListener(event_type_names::kCancel, listener_cancel);
  auto reset = [&] {
    listener_change->ClearInvoked();
    listener_cancel->ClearInvoked();
  };

  auto* const selection_1 = MakeGarbageCollected<FileList>();
  selection_1->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/A.txt"));
  file_input->SetFilesAndDispatchEvents(selection_1);
  EXPECT_TRUE(listener_change->invoked);
  EXPECT_FALSE(listener_cancel->invoked);

  reset();
  auto* const selection_2 = MakeGarbageCollected<FileList>();
  selection_2->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/A.txt"));
  file_input->SetFilesAndDispatchEvents(selection_2);
  EXPECT_FALSE(listener_change->invoked);
  EXPECT_TRUE(listener_cancel->invoked);
}

// Tests selecting same files twice should fire cancel event second time.
TEST(FileInputTypeTest, SetFilesFireCorrectEventsForSameFiles) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;

  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);
  auto* listener_change = MakeGarbageCollected<MockEventListener>();
  auto* listener_cancel = MakeGarbageCollected<MockEventListener>();
  input->addEventListener(event_type_names::kChange, listener_change);
  input->addEventListener(event_type_names::kCancel, listener_cancel);
  input->SetBooleanAttribute(html_names::kMultipleAttr, true);
  auto reset = [&] {
    listener_change->ClearInvoked();
    listener_cancel->ClearInvoked();
  };

  auto* const selection_1 = MakeGarbageCollected<FileList>();
  selection_1->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/A.txt"));
  selection_1->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/B.txt"));
  file_input->SetFilesAndDispatchEvents(selection_1);
  EXPECT_TRUE(listener_change->invoked);
  EXPECT_FALSE(listener_cancel->invoked);

  reset();
  auto* const selection_2 = MakeGarbageCollected<FileList>();
  selection_2->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/A.txt"));
  selection_2->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/B.txt"));
  file_input->SetFilesAndDispatchEvents(selection_2);
  EXPECT_FALSE(listener_change->invoked);
  EXPECT_TRUE(listener_cancel->invoked);
}

// Tests selecting different file after first selection should fire change
// event.
TEST(FileInputTypeTest, SetFilesFireCorrectEventsForDifferentFile) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;

  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);
  auto* listener_change = MakeGarbageCollected<MockEventListener>();
  auto* listener_cancel = MakeGarbageCollected<MockEventListener>();
  input->addEventListener(event_type_names::kChange, listener_change);
  input->addEventListener(event_type_names::kCancel, listener_cancel);
  auto reset = [&] {
    listener_change->ClearInvoked();
    listener_cancel->ClearInvoked();
  };

  auto* const selection_1 = MakeGarbageCollected<FileList>();
  selection_1->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/A.txt"));
  file_input->SetFilesAndDispatchEvents(selection_1);
  EXPECT_TRUE(listener_change->invoked);
  EXPECT_FALSE(listener_cancel->invoked);

  reset();
  auto* const selection_2 = MakeGarbageCollected<FileList>();
  selection_2->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/B.txt"));
  file_input->SetFilesAndDispatchEvents(selection_2);
  EXPECT_TRUE(listener_change->invoked);
  EXPECT_FALSE(listener_cancel->invoked);
}

// Tests selecting different files after first selection should fire change
// event.
TEST(FileInputTypeTest, SetFilesFireCorrectEventsForDifferentFiles) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;

  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);
  auto* listener_change = MakeGarbageCollected<MockEventListener>();
  auto* listener_cancel = MakeGarbageCollected<MockEventListener>();
  input->addEventListener(event_type_names::kChange, listener_change);
  input->addEventListener(event_type_names::kCancel, listener_cancel);
  input->SetBooleanAttribute(html_names::kMultipleAttr, true);
  auto reset = [&] {
    listener_change->ClearInvoked();
    listener_cancel->ClearInvoked();
  };

  auto* const selection_1 = MakeGarbageCollected<FileList>();
  selection_1->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/A.txt"));
  selection_1->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/B.txt"));
  file_input->SetFilesAndDispatchEvents(selection_1);
  EXPECT_TRUE(listener_change->invoked);
  EXPECT_FALSE(listener_cancel->invoked);

  reset();
  auto* const selection_2 = MakeGarbageCollected<FileList>();
  selection_2->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/A.txt"));
  file_input->SetFilesAndDispatchEvents(selection_2);
  EXPECT_TRUE(listener_change->invoked);
  EXPECT_FALSE(listener_cancel->invoked);
}

// Tests clearing selection (click cancel in file chooser) after selection
// should fire change event.
TEST(FileInputTypeTest, SetFilesFireCorrectEventsCancelWithSelection) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;

  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);
  auto* listener_change = MakeGarbageCollected<MockEventListener>();
  auto* listener_cancel = MakeGarbageCollected<MockEventListener>();
  input->addEventListener(event_type_names::kChange, listener_change);
  input->addEventListener(event_type_names::kCancel, listener_cancel);
  input->SetBooleanAttribute(html_names::kMultipleAttr, true);
  auto reset = [&] {
    listener_change->ClearInvoked();
    listener_cancel->ClearInvoked();
  };

  auto* const selection_1 = MakeGarbageCollected<FileList>();
  selection_1->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/A.txt"));
  selection_1->Append(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/path/to/B.txt"));
  file_input->SetFilesAndDispatchEvents(selection_1);
  EXPECT_TRUE(listener_change->invoked);
  EXPECT_FALSE(listener_cancel->invoked);

  reset();
  auto* const selection_2 = MakeGarbageCollected<FileList>();
  file_input->SetFilesAndDispatchEvents(selection_2);
  EXPECT_TRUE(listener_change->invoked);
  EXPECT_FALSE(listener_cancel->invoked);
}

// Tests clearing selection (click cancel in file chooser) without selection
// should fire cancel event.
TEST(FileInputTypeTest, SetFilesFireCorrectEventsCancelWithoutSelection) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;

  auto* document =
      Document::CreateForTest(execution_context.GetExecutionContext());
  auto* input = MakeGarbageCollected<HTMLInputElement>(*document);
  InputType* file_input = MakeGarbageCollected<FileInputType>(*input);
  auto* listener_change = MakeGarbageCollected<MockEventListener>();
  auto* listener_cancel = MakeGarbageCollected<MockEventListener>();
  input->addEventListener(event_type_names::kChange, listener_change);
  input->addEventListener(event_type_names::kCancel, listener_cancel);
  input->SetBooleanAttribute(html_names::kMultipleAttr, true);

  auto* const selection = MakeGarbageCollected<FileList>();
  file_input->SetFilesAndDispatchEvents(selection);
  EXPECT_FALSE(listener_change->invoked);
  EXPECT_TRUE(listener_cancel->invoked);
}

TEST(FileInputTypeTest, DisconnectDuringCancelNestedLoopAndReopen) {
  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper helper;
  helper.Initialize();
  LocalFrame* frame = helper.LocalMainFrame()->GetFrame();
  ASSERT_TRUE(frame);

  Document& doc = *frame->GetDocument();
  doc.body()->SetInnerHTMLWithoutTrustedTypes(
      "<input id=first type=file><input id=second type=file>");
  auto& first_input =
      *To<HTMLInputElement>(doc.getElementById(AtomicString("first")));
  auto& second_input =
      *To<HTMLInputElement>(doc.getElementById(AtomicString("second")));

  base::RunLoop open_first_loop;
  MockFileChooser chooser(frame->GetBrowserInterfaceBroker(),
                          open_first_loop.QuitClosure());

  LocalFrame::NotifyUserActivation(
      frame, mojom::blink::UserActivationNotificationType::kInteraction);
  first_input.click();
  open_first_loop.Run();

  bool cancel_handled = false;
  base::RunLoop open_second_loop;
  first_input.addEventListener(
      event_type_names::kCancel,
      MakeGarbageCollected<OnceActionEventListener>(blink::BindOnce(
          [](Document* doc, LocalFrame* frame, HTMLInputElement* first_input,
             HTMLInputElement* second_input, MockFileChooser* chooser,
             base::OnceClosure quit_second, bool* cancel_handled) {
            *cancel_handled = true;
            EXPECT_EQ(first_input,
                      doc->QuerySelector(AtomicString("input:open")));

            chooser->SetQuitClosure(std::move(quit_second));
            chooser->DisconnectReceivers();
            base::RunLoop(base::RunLoop::Type::kNestableTasksAllowed)
                .RunUntilIdle();

            // Replace `first_input`'s chooser and queue a chooser on
            // `second_input` while `DidChooseFiles()` is still on the stack.
            LocalFrame::NotifyUserActivation(
                frame,
                mojom::blink::UserActivationNotificationType::kInteraction);
            first_input->click();

            LocalFrame::NotifyUserActivation(
                frame,
                mojom::blink::UserActivationNotificationType::kInteraction);
            second_input->click();
          },
          WrapPersistent(&doc), WrapPersistent(frame),
          WrapPersistent(&first_input), WrapPersistent(&second_input),
          blink::Unretained(&chooser), open_second_loop.QuitClosure(),
          blink::Unretained(&cancel_handled))));

  chooser.CancelFileChooserWithoutFlush();
  open_second_loop.Run();
  EXPECT_TRUE(cancel_handled);
  EXPECT_EQ(&second_input, doc.QuerySelector(AtomicString("input:open")));

  chooser.ResponseOnOpenFileChooser(FileChooserFileInfoList());
  EXPECT_EQ(nullptr, doc.QuerySelector(AtomicString("input:open")));
}

TEST(FileInputTypeTest, DisconnectDuringDirectoryEnumerationNestedLoop) {
  test::TaskEnvironment task_environment;
  ScopedNullExecutionContext execution_context;
  auto* chrome_client = MakeGarbageCollected<WebKitDirectoryChromeClient>();
  auto page_holder =
      std::make_unique<DummyPageHolder>(gfx::Size(), chrome_client);
  Document& doc = page_holder->GetDocument();

  doc.body()->SetInnerHTMLWithoutTrustedTypes(
      "<input type=file webkitdirectory>");
  auto& input = *To<HTMLInputElement>(doc.body()->firstChild());

  base::RunLoop first_drop_loop;
  MockFileChooser chooser(doc.GetFrame()->GetBrowserInterfaceBroker(),
                          first_drop_loop.QuitClosure());

  base::RunLoop second_drop_loop;
  bool first_change_handled = false;
  input.addEventListener(
      event_type_names::kChange,
      MakeGarbageCollected<OnceActionEventListener>(blink::BindOnce(
          [](MockFileChooser* chooser, ExecutionContext* context,
             HTMLInputElement* input, base::OnceClosure second_drop_quit,
             bool* first_change_handled) {
            *first_change_handled = true;
            chooser->DisconnectReceivers();
            base::RunLoop(base::RunLoop::Type::kNestableTasksAllowed)
                .RunUntilIdle();

            // Replace `input`'s active directory chooser while `DidChooseFiles`
            // is still executing on the stack.
            chooser->SetQuitClosure(std::move(second_drop_quit));
            DragData second_drag(DataObject::Create(), gfx::PointF(),
                                 gfx::PointF(), kDragOperationCopy, false);
            second_drag.PlatformData()->Add(
                MakeGarbageCollected<File>(context, "/second/folder"));
            input->ReceiveDroppedFiles(&second_drag);
          },
          blink::Unretained(&chooser),
          WrapPersistent(&execution_context.GetExecutionContext()),
          WrapPersistent(&input), second_drop_loop.QuitClosure(),
          blink::Unretained(&first_change_handled))));

  DragData first_drag(DataObject::Create(), gfx::PointF(), gfx::PointF(),
                      kDragOperationCopy, false);
  first_drag.PlatformData()->Add(MakeGarbageCollected<File>(
      &execution_context.GetExecutionContext(), "/first/folder"));
  input.ReceiveDroppedFiles(&first_drag);
  first_drop_loop.Run();

  FileChooserFileInfoList first_files;
  first_files.push_back(
      CreateFileChooserFileInfoNative("/first/folder/a.txt", "a.txt"));
  chooser.ResponseOnOpenFileChooserWithoutFlush(std::move(first_files));
  second_drop_loop.Run();
  EXPECT_TRUE(first_change_handled);

  chooser.ResponseOnOpenFileChooser(FileChooserFileInfoList());
  ASSERT_EQ(1u, input.files()->length());
  EXPECT_EQ("a.txt", input.files()->item(0)->name());
}

// Verifies that ChromeClientImpl::file_chooser_queue_ keeps a detached
// <input type=file> alive across GC while its chooser is open (so change events
// still fire), and allows it to be collected with no leak cycle once closed.
TEST(FileInputTypeTest, DetachedInputSurvivesGCWhileFileChooserOpen) {
  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper helper;
  helper.Initialize();
  LocalFrame* frame = helper.LocalMainFrame()->GetFrame();
  ASSERT_TRUE(frame);

  base::RunLoop open_loop;
  MockFileChooser chooser(frame->GetBrowserInterfaceBroker(),
                          open_loop.QuitClosure());

  WeakPersistent<HTMLInputElement> weak_input;
  WeakPersistent<MockEventListener> weak_listener;
  {
    auto* input = MakeGarbageCollected<HTMLInputElement>(*frame->GetDocument());
    input->setType(input_type_names::kFile);
    auto* listener = MakeGarbageCollected<MockEventListener>();
    input->addEventListener(event_type_names::kChange, listener);
    weak_input = input;
    weak_listener = listener;

    LocalFrame::NotifyUserActivation(
        frame, mojom::blink::UserActivationNotificationType::kInteraction);
    input->click();
  }
  open_loop.Run();

  // While the file chooser is open, the detached input must stay alive across
  // a full GC.
  ThreadState::Current()->CollectAllGarbageForTesting();
  ASSERT_TRUE(weak_input);
  ASSERT_TRUE(weak_listener);

  FileChooserFileInfoList files;
  files.push_back(CreateFileChooserFileInfoNative("/path/to/a.txt", "a.txt"));
  chooser.ResponseOnOpenFileChooser(std::move(files));
  EXPECT_TRUE(weak_listener->invoked);

  // Once the chooser closes, the detached input and its chooser should be
  // collectible (no reference cycle).
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_input);
  EXPECT_FALSE(weak_listener);
}

// Verifies that an in-flight EnumerateChosenDirectory() keeps a detached
// <input type=file webkitdirectory> alive across GC (so change events still
// fire), and allows it to be collected with no leak cycle once enumeration
// completes.
TEST(FileInputTypeTest, DetachedInputSurvivesGCWhileEnumeratingDirectory) {
  test::TaskEnvironment task_environment;
  auto page_holder = std::make_unique<DummyPageHolder>();
  Document& doc = page_holder->GetDocument();

  base::RunLoop enum_loop;
  MockFileChooser chooser(doc.GetFrame()->GetBrowserInterfaceBroker(),
                          enum_loop.QuitClosure());

  WeakPersistent<HTMLInputElement> weak_input;
  WeakPersistent<MockEventListener> weak_listener;
  {
    auto* input = MakeGarbageCollected<HTMLInputElement>(doc);
    input->setType(input_type_names::kFile);
    input->SetBooleanAttribute(html_names::kWebkitdirectoryAttr, true);
    auto* listener = MakeGarbageCollected<MockEventListener>();
    input->addEventListener(event_type_names::kChange, listener);
    weak_input = input;
    weak_listener = listener;

    DragData drag_data(DataObject::Create(), gfx::PointF(), gfx::PointF(),
                       kDragOperationCopy, false);
    drag_data.PlatformData()->Add(
        MakeGarbageCollected<File>(doc.GetExecutionContext(), "/path/to/dir"));
    input->ReceiveDroppedFiles(&drag_data);
  }
  enum_loop.Run();

  // While directory enumeration is in flight, the detached input must stay
  // alive across a full GC.
  ThreadState::Current()->CollectAllGarbageForTesting();
  ASSERT_TRUE(weak_input);
  ASSERT_TRUE(weak_listener);

  FileChooserFileInfoList files;
  files.push_back(
      CreateFileChooserFileInfoNative("/path/to/dir/a.txt", "a.txt"));
  chooser.ResponseOnOpenFileChooser(std::move(files));
  EXPECT_TRUE(weak_listener->invoked);

  // Once enumeration completes, the detached input and its chooser should be
  // collectible (no reference cycle).
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_input);
  EXPECT_FALSE(weak_listener);
}

// Verifies that detaching an iframe while EnumerateChosenDirectory() is in
// flight resets the Mojo remote via ContextDestroyed() so the detached input
// and FileChooser can be garbage collected without waiting for a browser
// response.
TEST(FileInputTypeTest,
     IframeDetachedDuringDirectoryEnumerationCollectsChooser) {
  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper helper;
  helper.Initialize();
  LocalFrame* main_frame = helper.LocalMainFrame()->GetFrame();
  ASSERT_TRUE(main_frame);

  Document& main_doc = *main_frame->GetDocument();
  main_doc.body()->SetInnerHTMLWithoutTrustedTypes("<iframe></iframe>");
  auto* iframe = To<Element>(main_doc.body()->firstChild());

  base::RunLoop enum_loop;
  MockFileChooser chooser(main_frame->GetBrowserInterfaceBroker(),
                          enum_loop.QuitClosure());

  LocalFrame* child_frame = To<LocalFrame>(main_frame->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  WeakPersistent<HTMLInputElement> weak_input;
  WeakPersistent<MockEventListener> weak_listener;
  {
    Document& child_doc = *child_frame->GetDocument();
    auto* input = MakeGarbageCollected<HTMLInputElement>(child_doc);
    input->setType(input_type_names::kFile);
    input->SetBooleanAttribute(html_names::kWebkitdirectoryAttr, true);
    auto* listener = MakeGarbageCollected<MockEventListener>();
    input->addEventListener(event_type_names::kChange, listener);
    weak_input = input;
    weak_listener = listener;

    DragData drag_data(DataObject::Create(), gfx::PointF(), gfx::PointF(),
                       kDragOperationCopy, false);
    drag_data.PlatformData()->Add(MakeGarbageCollected<File>(
        child_doc.GetExecutionContext(), "/path/to/dir"));
    input->ReceiveDroppedFiles(&drag_data);
  }
  enum_loop.Run();

  // While the iframe is still attached and enumeration is in flight, the
  // detached input stays alive across GC.
  ThreadState::Current()->CollectAllGarbageForTesting();
  ASSERT_TRUE(weak_input);
  ASSERT_TRUE(weak_listener);

  // Detaching the iframe destroys its ExecutionContext, resetting the
  // HeapMojoRemote and releasing the Persistent<FileChooser> even though the
  // browser has not responded.
  iframe->remove();
  EXPECT_TRUE(child_frame->IsDetached());
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(weak_input);
  EXPECT_FALSE(weak_listener);

  // Flush the Mojo pipe disconnect to MockFileChooser before teardown.
  base::RunLoop().RunUntilIdle();
}

// Verifies that detaching an iframe while its file chooser is open disconnects
// the iframe's input (suppressing events) while still delivering the browser's
// Mojo response to unblock ChromeClientImpl::file_chooser_queue_ for the page.
TEST(FileInputTypeTest, IframeDetachedWhileFileChooserOpenUnblocksQueue) {
  test::TaskEnvironment task_environment;
  frame_test_helpers::WebViewHelper helper;
  helper.Initialize();
  LocalFrame* main_frame = helper.LocalMainFrame()->GetFrame();
  ASSERT_TRUE(main_frame);

  Document& main_doc = *main_frame->GetDocument();
  main_doc.body()->SetInnerHTMLWithoutTrustedTypes(
      "<iframe></iframe><input type=file>");
  auto* iframe = To<Element>(main_doc.body()->firstChild());
  auto* main_input = To<HTMLInputElement>(main_doc.body()->lastChild());

  base::RunLoop open_child_loop;
  // In unit tests, frames without a bound BrowserInterfaceBroker share the
  // empty BrowserInterfaceBrokerProxy singleton, so one MockFileChooser handles
  // both frames.
  MockFileChooser chooser(main_frame->GetBrowserInterfaceBroker(),
                          open_child_loop.QuitClosure());

  LocalFrame* child_frame = To<LocalFrame>(main_frame->Tree().FirstChild());
  ASSERT_TRUE(child_frame);

  Document& child_doc = *child_frame->GetDocument();
  child_doc.body()->SetInnerHTMLWithoutTrustedTypes("<input type=file>");
  auto* child_input = To<HTMLInputElement>(child_doc.body()->firstChild());
  auto* child_change_listener = MakeGarbageCollected<MockEventListener>();
  child_input->addEventListener(event_type_names::kChange,
                                child_change_listener);

  LocalFrame::NotifyUserActivation(
      child_frame, mojom::blink::UserActivationNotificationType::kInteraction);
  child_input->click();
  open_child_loop.Run();

  // Detach the iframe while its file chooser is still open and trigger GC.
  Persistent<MockEventListener> keep_child_listener(child_change_listener);
  iframe->remove();
  EXPECT_TRUE(child_frame->IsDetached());
  ThreadState::Current()->CollectAllGarbageForTesting();

  // Queue a chooser on the main frame while the detached iframe's chooser is
  // still active.
  base::RunLoop open_main_loop;
  chooser.SetQuitClosure(open_main_loop.QuitClosure());
  LocalFrame::NotifyUserActivation(
      main_frame, mojom::blink::UserActivationNotificationType::kInteraction);
  main_input->click();

  // Closing the detached iframe's chooser must not dispatch events to the
  // detached input, and must still run DidCloseChooser() to open the main
  // frame's queued chooser.
  FileChooserFileInfoList child_files;
  child_files.push_back(
      CreateFileChooserFileInfoNative("/path/to/child.txt", "child.txt"));
  chooser.ResponseOnOpenFileChooser(std::move(child_files));
  open_main_loop.Run();
  EXPECT_FALSE(keep_child_listener->invoked);

  FileChooserFileInfoList main_files;
  main_files.push_back(
      CreateFileChooserFileInfoNative("/path/to/main.txt", "main.txt"));
  chooser.ResponseOnOpenFileChooser(std::move(main_files));
  ASSERT_EQ(1u, main_input->files()->length());
  EXPECT_EQ("main.txt", main_input->files()->item(0)->name());
}

}  // namespace blink
