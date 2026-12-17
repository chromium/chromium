// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/file_upload_panel/coordinator/file_upload_panel_coordinator.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/test_future.h"
#import "ios/chrome/browser/file_upload_panel/coordinator/file_upload_panel_mediator.h"
#import "ios/chrome/browser/file_upload_panel/ui/constants.h"
#import "ios/chrome/browser/file_upload_panel/ui/context_menu_presenter.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/file_upload_panel_commands.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_event.h"
#import "ios/chrome/browser/web/model/choose_file/choose_file_tab_helper.h"
#import "ios/chrome/browser/web/model/choose_file/fake_choose_file_controller.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/fakes/fake_ui_view_controller.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Swizzles `NSURL` security-scoped resource start/stop methods for the lifetime
// of the object and counts invocations.
class ScopedSecurityScopedAccessSwizzler {
 public:
  explicit ScopedSecurityScopedAccessSwizzler(bool grant_access) {
    base::WeakPtr<ScopedSecurityScopedAccessSwizzler> weak_this =
        weak_factory_.GetWeakPtr();
    start_swizzler_.emplace(
        [NSURL class], @selector(startAccessingSecurityScopedResource),
        ^BOOL(NSURL*) {
          if (ScopedSecurityScopedAccessSwizzler* strong_this =
                  weak_this.get()) {
            ++strong_this->start_count_;
          }
          return grant_access ? YES : NO;
        });
    stop_swizzler_.emplace(
        [NSURL class], @selector(stopAccessingSecurityScopedResource),
        ^(NSURL*) {
          if (ScopedSecurityScopedAccessSwizzler* strong_this =
                  weak_this.get()) {
            ++strong_this->stop_count_;
          }
        });
  }

  int start_count() const { return start_count_; }
  int stop_count() const { return stop_count_; }

 private:
  int start_count_ = 0;
  int stop_count_ = 0;
  std::optional<ScopedBlockSwizzler> start_swizzler_;
  std::optional<ScopedBlockSwizzler> stop_swizzler_;
  base::WeakPtrFactory<ScopedSecurityScopedAccessSwizzler> weak_factory_{this};
};

}  // namespace

// Test suite for `FileUploadPanelCoordinator`.
class FileUploadPanelCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_.emplace(profile_.get());
    base_view_controller_ = [[FakeUIViewController alloc] init];

    auto web_state = std::make_unique<web::FakeWebState>();
    web_state_ = web_state.get();
    ChooseFileTabHelper::CreateForWebState(web_state_);
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    file_upload_panel_handler_ =
        OCMStrictProtocolMock(@protocol(FileUploadPanelCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:file_upload_panel_handler_
                     forProtocol:@protocol(FileUploadPanelCommands)];
  }

  void TearDown() override {
    if (@available(iOS 18.4, *)) {
      [coordinator_ stop];
      coordinator_ = nil;
    }
    [mock_camera_picker_ stopMocking];
    mock_camera_picker_ = nil;
    [mock_document_picker_ stopMocking];
    mock_document_picker_ = nil;
    [mock_context_menu_presenter_ stopMocking];
    mock_context_menu_presenter_ = nil;
    [mock_context_menu_config_ stopMocking];
    mock_context_menu_config_ = nil;
    PlatformTest::TearDown();
  }

  // Starts `coordinator_` for `event` and wires submission recording.
  void StartCoordinatorWithEvent(ChooseFileEvent event)
      API_AVAILABLE(ios(18.4)) {
    submit_future_.Clear();

    auto controller =
        std::make_unique<FakeChooseFileController>(std::move(event));
    controller->SetSubmitSelectionCompletion(
        base::BindOnce(&FileUploadPanelCoordinatorTest::OnSelectionSubmitted,
                       base::Unretained(this)));
    ChooseFileTabHelper::FromWebState(web_state_)
        ->StartChoosingFiles(std::move(controller));

    coordinator_ = [[FileUploadPanelCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:&browser_.value()];
    [coordinator_ start];
  }

  // Starts `coordinator_` for a directory-only selection event and returns the
  // presented `UIDocumentPickerViewController`.
  UIDocumentPickerViewController* StartDirectoryPickerCoordinator()
      API_AVAILABLE(ios(18.4)) {
    ChooseFileEvent event = ChooseFileEvent::Builder()
                                .SetWebState(web_state_)
                                .SetOnlyAllowDirectory(true)
                                .Build();
    StartCoordinatorWithEvent(std::move(event));
    return PresentedDocumentPicker();
  }

  // Starts `coordinator_` with a stubbed camera picker for a `kUser` capture
  // event and returns the delegate assigned to the camera picker.
  id<UIImagePickerControllerDelegate> StartCameraCoordinator()
      API_AVAILABLE(ios(18.4)) {
    mock_camera_picker_ = OCMClassMock([UIImagePickerController class]);
    OCMStub([mock_camera_picker_
                isSourceTypeAvailable:UIImagePickerControllerSourceTypeCamera])
        .andReturn(YES);
    OCMStub(
        [mock_camera_picker_
            isCameraDeviceAvailable:UIImagePickerControllerCameraDeviceFront])
        .andReturn(YES);
    OCMStub([mock_camera_picker_ availableMediaTypesForSourceType:
                                     UIImagePickerControllerSourceTypeCamera])
        .andReturn(@[ UTTypeImage.identifier ]);
    OCMStub([mock_camera_picker_ alloc]).andReturn(mock_camera_picker_);

    __block id<UIImagePickerControllerDelegate> captured_delegate = nil;
    OCMExpect([mock_camera_picker_
        setDelegate:[OCMArg checkWithBlock:^BOOL(id delegate) {
          captured_delegate = delegate;
          return delegate != nil;
        }]]);
    OCMExpect([mock_camera_picker_
        setSourceType:UIImagePickerControllerSourceTypeCamera]);
    OCMExpect([mock_camera_picker_
        setCameraDevice:UIImagePickerControllerCameraDeviceFront]);

    ChooseFileEvent event = ChooseFileEvent::Builder()
                                .SetWebState(web_state_)
                                .SetCapture(ChooseFileCaptureType::kUser)
                                .Build();
    StartCoordinatorWithEvent(std::move(event));
    return captured_delegate;
  }

  // Returns the presented `UIDocumentPickerViewController`.
  UIDocumentPickerViewController* PresentedDocumentPicker() {
    return base::apple::ObjCCastStrict<UIDocumentPickerViewController>(
        base_view_controller_.presentedViewController);
  }

  void OnSelectionSubmitted(const FakeChooseFileController& controller) {
    submit_future_.SetValue([controller.submitted_file_urls() copy]);
  }

  web::WebTaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::optional<TestBrowser> browser_;
  raw_ptr<web::FakeWebState> web_state_ = nullptr;
  FakeUIViewController* base_view_controller_ = nil;
  id<FileUploadPanelCommands> file_upload_panel_handler_ = nil;
  API_AVAILABLE(ios(18.4)) FileUploadPanelCoordinator* coordinator_ = nil;
  id mock_camera_picker_ = nil;
  id mock_document_picker_ = nil;
  id mock_context_menu_presenter_ = nil;
  id mock_context_menu_config_ = nil;
  base::test::TestFuture<NSArray<NSURL*>*> submit_future_;
};

// Parameterized test suite for single and multiple file selection via the
// document picker.
class FileUploadPanelCoordinatorFileSelectionTest
    : public FileUploadPanelCoordinatorTest,
      public testing::WithParamInterface<bool> {};

// Tests that picking single or multiple files configures
// `allowsMultipleSelection` on the document picker, submits the URLs, and
// records success histograms.
TEST_P(FileUploadPanelCoordinatorFileSelectionTest, SelectsFiles) {
  if (@available(iOS 18.4, *)) {
    const bool allow_multiple = GetParam();
    ChooseFileEvent event = ChooseFileEvent::Builder()
                                .SetWebState(web_state_)
                                .SetAllowMultipleFiles(allow_multiple)
                                .SetAcceptMimeTypes({"text/plain"})
                                .Build();
    StartCoordinatorWithEvent(std::move(event));

    UIDocumentPickerViewController* picker = PresentedDocumentPicker();
    ASSERT_TRUE(picker);
    EXPECT_EQ(allow_multiple, picker.allowsMultipleSelection);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.EntryPointVariant",
        FileUploadPanelEntryPointVariant::kFilePicker, 1);

    NSArray<NSURL*>* file_urls =
        allow_multiple ? @[
          [NSURL fileURLWithPath:@"/tmp/file1.txt"],
          [NSURL fileURLWithPath:@"/tmp/file2.txt"],
        ]
                       : @[ [NSURL fileURLWithPath:@"/tmp/file1.txt"] ];
    OCMExpect([file_upload_panel_handler_ hideFileUploadPanel]);
    [picker.delegate documentPicker:picker didPickDocumentsAtURLs:file_urls];

    const int expected_count = static_cast<int>(file_urls.count);
    ASSERT_TRUE(submit_future_.IsReady());
    EXPECT_NSEQ(file_urls, submit_future_.Take());
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.FilePicker.Result", true, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.FilePicker.FileCount", expected_count, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.SubmittedFileCount", expected_count, 1);
    EXPECT_OCMOCK_VERIFY(file_upload_panel_handler_);
  }
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    FileUploadPanelCoordinatorFileSelectionTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "MultipleFiles" : "SingleFile";
    });

// Parameterized test suite verifying `UIDocumentPickerViewController`
// initialization arguments for file and directory selection.
class FileUploadPanelCoordinatorDocumentPickerConfigTest
    : public FileUploadPanelCoordinatorTest,
      public testing::WithParamInterface<bool> {};

// Tests that presenting the document picker forwards `acceptedDocumentTypes`
// and enables `asCopy` for files while disabling it for directories.
TEST_P(FileUploadPanelCoordinatorDocumentPickerConfigTest,
       ConfiguresContentTypesAndAsCopy) {
  if (@available(iOS 18.4, *)) {
    const bool is_directory = GetParam();
    mock_document_picker_ =
        OCMClassMock([UIDocumentPickerViewController class]);
    OCMStub([mock_document_picker_ alloc]).andReturn(mock_document_picker_);
    NSArray<UTType*>* expected_types = is_directory
                                           ? @[ UTTypeFolder, UTTypeInvalid() ]
                                           : @[ UTTypePlainText ];
    OCMExpect([mock_document_picker_
                  initForOpeningContentTypes:expected_types
                                      asCopy:is_directory ? NO : YES])
        .andReturn(mock_document_picker_);

    ChooseFileEvent::Builder builder;
    builder.SetWebState(web_state_);
    if (is_directory) {
      builder.SetOnlyAllowDirectory(true);
    } else {
      builder.SetAcceptMimeTypes({"text/plain"});
    }
    StartCoordinatorWithEvent(builder.Build());

    EXPECT_EQ(mock_document_picker_,
              base_view_controller_.presentedViewController);
    EXPECT_OCMOCK_VERIFY(mock_document_picker_);
  }
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    FileUploadPanelCoordinatorDocumentPickerConfigTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "Directory" : "File";
    });

// Tests that a single-file context menu uses the singular "Choose File" label
// and invoking that action presents the document picker.
TEST_F(FileUploadPanelCoordinatorTest, ContextMenuSingleFileAction) {
  if (@available(iOS 18.4, *)) {
    mock_context_menu_presenter_ = OCMClassMock([ContextMenuPresenter class]);
    OCMStub([mock_context_menu_presenter_ alloc])
        .andReturn(mock_context_menu_presenter_);
    OCMStub([mock_context_menu_presenter_ initWithRootView:[OCMArg any]])
        .andReturn(mock_context_menu_presenter_);
    __block id<UIContextMenuInteractionDelegate> captured_delegate = nil;
    OCMExpect([mock_context_menu_presenter_
        setContextMenuInteractionDelegate:[OCMArg checkWithBlock:^BOOL(
                                                      id delegate) {
          captured_delegate = delegate;
          return delegate != nil;
        }]]);

    ChooseFileEvent event = ChooseFileEvent::Builder()
                                .SetWebState(web_state_)
                                .SetAcceptMimeTypes({"image/*"})
                                .Build();
    StartCoordinatorWithEvent(std::move(event));
    ASSERT_TRUE(captured_delegate);

    mock_context_menu_config_ =
        OCMClassMock([UIContextMenuConfiguration class]);
    __block UIContextMenuActionProvider action_provider = nil;
    OCMExpect(
        [mock_context_menu_config_
            configurationWithIdentifier:[OCMArg isNil]
                        previewProvider:[OCMArg isNil]
                         actionProvider:[OCMArg checkWithBlock:^BOOL(
                                                    UIContextMenuActionProvider
                                                        provider) {
                           action_provider = [provider copy];
                           return provider != nil;
                         }]])
        .andReturn(mock_context_menu_config_);
    UIContextMenuInteraction* interaction =
        [[UIContextMenuInteraction alloc] initWithDelegate:captured_delegate];
    [captured_delegate contextMenuInteraction:interaction
               configurationForMenuAtLocation:CGPointZero];
    ASSERT_TRUE(action_provider);

    UIMenu* menu = action_provider(@[]);
    UIAction* choose_file_action = chrome_test_util::FindActionWithTitle(
        menu, l10n_util::GetNSString(
                  IDS_IOS_FILE_UPLOAD_PANEL_CHOOSE_FILE_ACTION_LABEL));
    ASSERT_TRUE(choose_file_action);

    [choose_file_action performWithSender:nil target:nil];
    EXPECT_TRUE(PresentedDocumentPicker());
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.ContextMenuActionVariant",
        FileUploadPanelContextMenuActionVariant::kFilePicker, 1);
    EXPECT_OCMOCK_VERIFY(mock_context_menu_presenter_);
    EXPECT_OCMOCK_VERIFY(mock_context_menu_config_);
  }
}

// Tests that cancelling the document picker cancels file selection and records
// the cancellation histogram without file count or security-scoped metrics.
TEST_F(FileUploadPanelCoordinatorTest, DirectFilePickerCancel) {
  if (@available(iOS 18.4, *)) {
    UIDocumentPickerViewController* picker = StartDirectoryPickerCoordinator();
    ASSERT_TRUE(picker);

    OCMExpect([file_upload_panel_handler_ hideFileUploadPanel]);
    [picker.delegate documentPickerWasCancelled:picker];

    ASSERT_TRUE(submit_future_.IsReady());
    EXPECT_EQ(nil, submit_future_.Take());
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.FilePicker.Result", false, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.SubmittedFileCount", 0, 1);
    histogram_tester_.ExpectTotalCount(
        "IOS.FileUploadPanel.FilePicker.FileCount", 0);
    histogram_tester_.ExpectTotalCount(
        "IOS.FileUploadPanel.SecurityScopedResource.AccessState", 0);
    EXPECT_OCMOCK_VERIFY(file_upload_panel_handler_);
  }
}

// Tests that picking a directory starts and stops security-scoped resource
// access even when the coordinator stops during submission.
TEST_F(FileUploadPanelCoordinatorTest, DirectFilePickerDirectorySelection) {
  if (@available(iOS 18.4, *)) {
    UIDocumentPickerViewController* picker = StartDirectoryPickerCoordinator();
    ASSERT_TRUE(picker);

    // Stop the coordinator when hidden during submission to verify resource
    // access is still balanced afterward.
    __weak FileUploadPanelCoordinator* weak_coordinator = coordinator_;
    OCMExpect([file_upload_panel_handler_ hideFileUploadPanel])
        .andDo(^(NSInvocation*) {
          [weak_coordinator stop];
        });

    ScopedSecurityScopedAccessSwizzler access_swizzler(/*grant_access=*/true);
    NSURL* directory_url = [NSURL fileURLWithPath:@"/tmp/selected_dir"];
    [picker.delegate documentPicker:picker
             didPickDocumentsAtURLs:@[ directory_url ]];

    EXPECT_EQ(1, access_swizzler.start_count());
    EXPECT_EQ(1, access_swizzler.stop_count());
    ASSERT_TRUE(submit_future_.IsReady());
    EXPECT_NSEQ(@[ directory_url ], submit_future_.Take());
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.FilePicker.Result", true, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.FilePicker.FileCount", 1, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.SecurityScopedResource.AccessState",
        FileUploadPanelSecurityScopedResourceAccessState::kStartedAndStopped,
        1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.SubmittedFileCount", 1, 1);
    EXPECT_OCMOCK_VERIFY(file_upload_panel_handler_);
  }
}

// Tests that failing to start security-scoped resource access for a picked
// directory cancels selection and records the failure access state.
TEST_F(FileUploadPanelCoordinatorTest,
       DirectFilePickerDirectorySelectionAccessDenied) {
  if (@available(iOS 18.4, *)) {
    UIDocumentPickerViewController* picker = StartDirectoryPickerCoordinator();
    ASSERT_TRUE(picker);

    ScopedSecurityScopedAccessSwizzler access_swizzler(/*grant_access=*/false);
    NSURL* directory_url = [NSURL fileURLWithPath:@"/tmp/denied_dir"];
    OCMExpect([file_upload_panel_handler_ hideFileUploadPanel]);
    [picker.delegate documentPicker:picker
             didPickDocumentsAtURLs:@[ directory_url ]];

    EXPECT_EQ(1, access_swizzler.start_count());
    EXPECT_EQ(0, access_swizzler.stop_count());
    ASSERT_TRUE(submit_future_.IsReady());
    EXPECT_EQ(nil, submit_future_.Take());
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.FilePicker.Result", true, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.FilePicker.FileCount", 1, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.SecurityScopedResource.AccessState",
        FileUploadPanelSecurityScopedResourceAccessState::kStartFailed, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.SubmittedFileCount", 0, 1);
    EXPECT_OCMOCK_VERIFY(file_upload_panel_handler_);
  }
}

// Tests that direct camera presentation configures the camera picker and
// cancelling it records `IOS.FileUploadPanel.Camera.Result` as false.
TEST_F(FileUploadPanelCoordinatorTest, DirectCameraPresentationAndCancel) {
  if (@available(iOS 18.4, *)) {
    id<UIImagePickerControllerDelegate> camera_delegate =
        StartCameraCoordinator();
    ASSERT_TRUE(camera_delegate);
    EXPECT_EQ(mock_camera_picker_,
              base_view_controller_.presentedViewController);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.EntryPointVariant",
        FileUploadPanelEntryPointVariant::kCamera, 1);

    OCMExpect([file_upload_panel_handler_ hideFileUploadPanel]);
    [camera_delegate imagePickerControllerDidCancel:mock_camera_picker_];

    ASSERT_TRUE(submit_future_.IsReady());
    EXPECT_EQ(nil, submit_future_.Take());
    histogram_tester_.ExpectUniqueSample("IOS.FileUploadPanel.Camera.Result",
                                         false, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.SubmittedFileCount", 0, 1);
    EXPECT_OCMOCK_VERIFY(mock_camera_picker_);
    EXPECT_OCMOCK_VERIFY(file_upload_panel_handler_);
  }
}

// Tests that capturing a photo submits the temporary JPEG file and records
// `IOS.FileUploadPanel.Camera.Result` as true.
TEST_F(FileUploadPanelCoordinatorTest, DirectCameraPresentationAndSubmit) {
  if (@available(iOS 18.4, *)) {
    id<UIImagePickerControllerDelegate> camera_delegate =
        StartCameraCoordinator();
    ASSERT_TRUE(camera_delegate);

    UIImage* image = ImageWithColor([UIColor whiteColor]);
    ASSERT_TRUE(image);
    NSDictionary<UIImagePickerControllerInfoKey, id>* media_info = @{
      UIImagePickerControllerMediaType : UTTypeImage.identifier,
      UIImagePickerControllerOriginalImage : image,
    };

    OCMExpect([file_upload_panel_handler_ hideFileUploadPanel]);
    [camera_delegate imagePickerController:mock_camera_picker_
             didFinishPickingMediaWithInfo:media_info];

    NSArray<NSURL*>* submitted_urls = submit_future_.Take();
    ASSERT_EQ(1u, submitted_urls.count);
    EXPECT_NSEQ(@"image.jpg", submitted_urls[0].lastPathComponent);
    const base::FilePath submitted_path =
        base::apple::NSURLToFilePath(submitted_urls[0]);
    EXPECT_TRUE(base::PathExists(submitted_path));
    base::DeletePathRecursively(submitted_path.DirName());
    histogram_tester_.ExpectUniqueSample("IOS.FileUploadPanel.Camera.Result",
                                         true, 1);
    histogram_tester_.ExpectUniqueSample(
        "IOS.FileUploadPanel.SubmittedFileCount", 1, 1);
    EXPECT_OCMOCK_VERIFY(mock_camera_picker_);
    EXPECT_OCMOCK_VERIFY(file_upload_panel_handler_);
  }
}
