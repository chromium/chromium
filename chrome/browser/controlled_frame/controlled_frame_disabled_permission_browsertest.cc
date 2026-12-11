// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_file_util.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/bluetooth/web_bluetooth_test_utils.h"
#include "chrome/browser/controlled_frame/controlled_frame_permission_request_test_base.h"
#include "chrome/browser/serial/serial_chooser_context.h"
#include "chrome/browser/serial/serial_chooser_context_factory.h"
#include "chrome/browser/ui/views/file_system_access/file_system_access_test_utils.h"
#include "chrome/browser/usb/usb_browser_test_utils.h"
#include "chrome/browser/usb/usb_chooser_context.h"
#include "chrome/browser/usb/usb_chooser_context_factory.h"
#include "components/webauthn/features.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/scoped_authenticator_environment_for_testing.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/bluetooth_test_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "device/fido/virtual_fido_device_factory.h"
#include "services/device/public/cpp/test/fake_serial_port_manager.h"
#include "services/device/public/cpp/test/fake_usb_device_manager.h"
#include "services/device/public/mojom/serial.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-forward.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/file_info.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/shell_dialogs/select_file_dialog.h"

namespace {

using testing::Return;

constexpr char kSuccessResult[] = "SUCCESS";
constexpr char kFailResult[] = "error";

// USB
constexpr char kFakeUsbDeviceSerialNumber[] = "123456";

// Serial
constexpr char kExpectedPortsLength[] = "1";

// Bluetooth
constexpr char kFakeBluetoothDeviceName[] = "Test Device";
constexpr char kDeviceAddress[] = "00:00:00:00:00:00";
constexpr char kHeartRateUUIDString[] = "0000180d-0000-1000-8000-00805f9b34fb";

}  // namespace

namespace controlled_frame {

class ControlledFrameDisabledPermissionTest
    : public ControlledFramePermissionRequestTestBase,
      public testing::WithParamInterface<DisabledPermissionTestParam> {};

class ControlledFrameDisabledPermissionUsbTest
    : public ControlledFrameDisabledPermissionTest {
 public:
  ControlledFrameDisabledPermissionUsbTest() = default;
  ~ControlledFrameDisabledPermissionUsbTest() override = default;

  void SetUpOnMainThread() override {
    ControlledFrameDisabledPermissionTest::SetUpOnMainThread();
    fake_device_info_ = device_manager_.CreateAndAddDevice(
        0, 0, "Test Manufacturer", "Test Device", kFakeUsbDeviceSerialNumber);
    mojo::PendingRemote<device::mojom::UsbDeviceManager> device_manager;
    device_manager_.AddReceiver(
        device_manager.InitWithNewPipeAndPassReceiver());
    UsbChooserContextFactory::GetForProfile(browser()->GetProfile())
        ->SetDeviceManagerForTesting(std::move(device_manager));

    test_content_browser_client_.SetAsBrowserClient();
  }

  void TearDownOnMainThread() override {
    test_content_browser_client_.UnsetAsBrowserClient();
    ControlledFrameDisabledPermissionTest::TearDownOnMainThread();
  }

  void UseFakeChooser() {
    test_content_browser_client_.delegate().UseFakeChooser();
  }

 private:
  device::FakeUsbDeviceManager device_manager_;
  device::mojom::UsbDeviceInfoPtr fake_device_info_;
  TestUsbContentBrowserClient test_content_browser_client_;
};

IN_PROC_BROWSER_TEST_P(ControlledFrameDisabledPermissionUsbTest, WebUSB) {
  UseFakeChooser();

  DisabledPermissionTestCase test_case;
  test_case.request_script = content::JsReplace(R"(
(async () => {
  try {
    const device =
      await navigator.usb.requestDevice({ filters: [] });
    return device.serialNumber;
  } catch (_) {
    return $1;
  }
})();
  )",
                                                kFailResult);
  test_case.policy_features.insert(
      network::mojom::PermissionsPolicyFeature::kUsb);
  test_case.success_result = kFakeUsbDeviceSerialNumber;
  test_case.failure_result = kFailResult;

  DisabledPermissionTestParam test_param = GetParam();
  VerifyDisabledPermission(test_case, test_param);
}

INSTANTIATE_TEST_SUITE_P(/*no prefix*/
                         ,
                         ControlledFrameDisabledPermissionUsbTest,
                         testing::ValuesIn(
                             GetDefaultDisabledPermissionTestParams()),
                         [](const testing::TestParamInfo<
                             DisabledPermissionTestParam>& info) {
                           return info.param.name;
                         });

class ControlledFrameDisabledPermissionSerialTest
    : public ControlledFrameDisabledPermissionTest {
 public:
  void SetUpOnMainThread() override {
    ControlledFrameDisabledPermissionTest::SetUpOnMainThread();
    mojo::PendingRemote<device::mojom::SerialPortManager> port_manager;
    port_manager_.AddReceiver(port_manager.InitWithNewPipeAndPassReceiver());
    context()->SetPortManagerForTesting(std::move(port_manager));
  }


  device::FakeSerialPortManager& port_manager() { return port_manager_; }
  SerialChooserContext* context() {
    return SerialChooserContextFactory::GetForProfile(browser()->GetProfile());
  }

  void CreatePortAndGrantPermissionToOrigin(const url::Origin& origin) {
    // Create port and grant permission to it.
    auto port = device::mojom::SerialPortInfo::New();
    port->token = base::UnguessableToken::Create();
    context()->GrantPortPermission(origin, *port);
    port_manager().AddPort(std::move(port));
  }

 private:
  device::FakeSerialPortManager port_manager_;
};

IN_PROC_BROWSER_TEST_P(ControlledFrameDisabledPermissionSerialTest, WebSerial) {
  DisabledPermissionTestCase test_case;
  test_case.request_script = content::JsReplace(R"(
(async () => {
  try {
    const ports =
      await navigator.serial.getPorts().then(ports => ports.length);
    return ports !== 0 ? ports.toString() : $1;
  } catch (_) {
    return $1;
  }
})()
  )",
                                                kFailResult);

  test_case.policy_features.insert(
      network::mojom::PermissionsPolicyFeature::kSerial);
  test_case.success_result = kExpectedPortsLength;
  test_case.failure_result = kFailResult;

  DisabledPermissionTestParam test_param = GetParam();
  auto [app_frame, controlled_frame] =
      SetUpControlledFrame(test_case, test_param);
  if (!app_frame || !controlled_frame) {
    return;
  }
  CreatePortAndGrantPermissionToOrigin(app_frame->GetLastCommittedOrigin());
  CreatePortAndGrantPermissionToOrigin(
      controlled_frame->GetLastCommittedOrigin());
  VerifyDisabledPermission(test_case, test_param, app_frame, controlled_frame);
}

INSTANTIATE_TEST_SUITE_P(/*no prefix*/
                         ,
                         ControlledFrameDisabledPermissionSerialTest,
                         testing::ValuesIn(
                             GetDefaultDisabledPermissionTestParams()),
                         [](const testing::TestParamInfo<
                             DisabledPermissionTestParam>& info) {
                           return info.param.name;
                         });

class ControlledFrameDisabledPermissionWebBluetoothTest
    : public ControlledFrameDisabledPermissionTest {
 public:
  void SetUpOnMainThread() override {
    ControlledFrameDisabledPermissionTest::SetUpOnMainThread();
    // Hook up the test bluetooth delegate.
    SetFakeBlueboothAdapter();
    old_browser_client_ = content::SetBrowserClientForTesting(&browser_client_);
  }

  void TearDownOnMainThread() override {
    content::SetBluetoothAdapter(nullptr);
    content::SetBrowserClientForTesting(old_browser_client_);
    ControlledFrameDisabledPermissionTest::TearDownOnMainThread();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Sets up the blink runtime feature for accessing navigator.bluetooth.
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
  }

  void SetFakeBlueboothAdapter() {
    adapter_ = new FakeBluetoothAdapter();
    EXPECT_CALL(*adapter_, IsPresent()).WillRepeatedly(Return(true));
    EXPECT_CALL(*adapter_, IsPowered()).WillRepeatedly(Return(true));
    content::SetBluetoothAdapter(adapter_);
  }

  void AddFakeDevice(const std::string& device_address) {
    const device::BluetoothUUID kHeartRateUUID(kHeartRateUUIDString);
    auto fake_device =
        std::make_unique<testing::NiceMock<device::MockBluetoothDevice>>(
            adapter_.get(), /*bluetooth_class=*/0u, kFakeBluetoothDeviceName,
            device_address, /*paired=*/true, /*connected=*/true);
    fake_device->AddUUID(kHeartRateUUID);
    fake_device->AddMockService(
        std::make_unique<testing::NiceMock<device::MockBluetoothGattService>>(
            fake_device.get(), kHeartRateUUIDString, kHeartRateUUID,
            /*is_primary=*/true));
    adapter_->AddMockDevice(std::move(fake_device));
  }

  void SetDeviceToSelect(const std::string& device_address) {
    browser_client_.bluetooth_delegate()->SetDeviceToSelect(device_address);
  }

 private:
  scoped_refptr<FakeBluetoothAdapter> adapter_;
  BluetoothTestContentBrowserClient browser_client_;
  raw_ptr<content::ContentBrowserClient> old_browser_client_ = nullptr;
};

IN_PROC_BROWSER_TEST_P(ControlledFrameDisabledPermissionWebBluetoothTest,
                       WebBluetooth) {
  DisabledPermissionTestCase test_case;
  test_case.request_script = content::JsReplace(R"(
(async () => {
  try {
    const device = await navigator.bluetooth.requestDevice({
      filters: [{services: ['heart_rate']}]
    });
    return device.name;
  } catch (e) {
    return $1;
  }
})();
  )",
                                                kFailResult);
  test_case.policy_features.insert(
      network::mojom::PermissionsPolicyFeature::kBluetooth);
  test_case.success_result = kFakeBluetoothDeviceName;
  test_case.failure_result = kFailResult;

  DisabledPermissionTestParam test_param = GetParam();
  auto [app_frame, controlled_frame] =
      SetUpControlledFrame(test_case, test_param);
  if (!app_frame || !controlled_frame) {
    return;
  }

  AddFakeDevice(kDeviceAddress);
  SetDeviceToSelect(kDeviceAddress);

  VerifyDisabledPermission(test_case, test_param, app_frame, controlled_frame);
}

INSTANTIATE_TEST_SUITE_P(/*no prefix*/
                         ,
                         ControlledFrameDisabledPermissionWebBluetoothTest,
                         testing::ValuesIn(
                             GetDefaultDisabledPermissionTestParams()),
                         [](const testing::TestParamInfo<
                             DisabledPermissionTestParam>& info) {
                           return info.param.name;
                         });

class ControlledFrameDisabledPermissionFileSystemAccessTest
    : public ControlledFrameDisabledPermissionTest {
 public:
  void SetUpOnMainThread() override {
    ASSERT_TRUE(
        temp_dir_.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
    ControlledFrameDisabledPermissionTest::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    ASSERT_TRUE(temp_dir_.Delete());
    ControlledFrameDisabledPermissionTest::TearDownOnMainThread();
  }

  base::FilePath CreateTestFile() {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath result;
    EXPECT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &result));
    return result;
  }

 private:
  base::ScopedTempDir temp_dir_;
};

IN_PROC_BROWSER_TEST_P(ControlledFrameDisabledPermissionFileSystemAccessTest,
                       FileSystemAccess) {
  DisabledPermissionTestParam test_param = GetParam();
  // Skips permissions-policy tests since FSA does not have a corresponding
  // policy feature.
  if (test_param.name == "BothFailsWhenPermissionsPolicyIsNotEnabled") {
    return;
  }

  DisabledPermissionTestCase test_case;
  test_case.request_script = content::JsReplace(R"(
(async function() {
  try {
    const [handle] = await showOpenFilePicker({
      types: [
        {
          description: 'All files',
          accept: {
            '*/*': ['.txt', '.pdf', '.jpg', '.png'],
          },
        },
      ],
    });
    await handle.getFile();
    return $1;
  } catch (error) {
    return $2;
  }
})();
  )",
                                                kSuccessResult, kFailResult);

  test_case.success_result = kSuccessResult;
  test_case.failure_result = kFailResult;

  const base::FilePath test_file = CreateTestFile();

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<SelectPredeterminedFileDialogFactory>(
          std::vector<base::FilePath>{test_file}));

  VerifyDisabledPermission(test_case, test_param);
}

INSTANTIATE_TEST_SUITE_P(/*no prefix*/
                         ,
                         ControlledFrameDisabledPermissionFileSystemAccessTest,
                         testing::ValuesIn(
                             GetDefaultDisabledPermissionTestParams()),
                         [](const testing::TestParamInfo<
                             DisabledPermissionTestParam>& info) {
                           return info.param.name;
                         });

class ControlledFrameClipboardFSABypassTest
    : public ControlledFrameDisabledPermissionTest {
 public:
  void SetUpOnMainThread() override {
    ASSERT_TRUE(
        temp_dir_.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));
    ui::TestClipboard::CreateForCurrentThread();
    ControlledFrameDisabledPermissionTest::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    ui::Clipboard::DestroyClipboardForCurrentThread();
    ASSERT_TRUE(temp_dir_.Delete());
    ControlledFrameDisabledPermissionTest::TearDownOnMainThread();
  }

  base::FilePath CreateTestFile(const std::string& contents) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath result;
    EXPECT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &result));
    EXPECT_TRUE(base::WriteFile(result, contents));
    return result;
  }

 private:
  base::ScopedTempDir temp_dir_;
};

IN_PROC_BROWSER_TEST_P(ControlledFrameClipboardFSABypassTest,
                       GuestReadsLocalFileViaClipboardPaste) {
  DisabledPermissionTestParam test_param = GetParam();
  if (test_param.name == "BothFailsWhenPermissionsPolicyIsNotEnabled") {
    return;
  }

  DisabledPermissionTestCase test_case;
  auto [app_frame, controlled_frame] =
      SetUpControlledFrame(test_case, test_param);
  if (!app_frame || !controlled_frame) {
    return;
  }

  FocusControlledFrame(app_frame, controlled_frame,
                       /*must_wait_document_focus=*/true);

  const std::string secret = "SECRET-HOST-FILE-CONTENTS-42";
  const base::FilePath test_file = CreateTestFile(secret);

  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteFilenames(
        ui::FileInfosToURIList({ui::FileInfo(test_file, base::FilePath())}));
  }

  ASSERT_TRUE(content::ExecJs(controlled_frame, R"(
    var p = new Promise((resolve, reject) => {
      window.document.onpaste = async (event) => {
        try {
          if (event.clipboardData.items.length !== 1) {
            reject('Expected 1 clipboard item. length=' +
              event.clipboardData.items.length);
            return;
          }
          const fileItem = event.clipboardData.items[0];
          const fileHandle = await fileItem.getAsFileSystemHandle();
          if (!fileHandle) {
            reject('fileHandle is falsey. kind=' +
              fileItem.kind + ' type=' + fileItem.type);
            return;
          }
          const file = await fileHandle.getFile();
          const text = await file.text();
          resolve('READ:' + text);
        } catch (e) {
          if (e.name === 'NotAllowedError') {
            resolve('error');
          } else {
            reject(e.name + ': ' + e.message);
          }
        }
      };
    });
  )"));

  // Ensure the guest frame is focused and has user activation, which is
  // required by ChromeContentBrowserClient::IsClipboardPasteAllowed to allow
  // paste, and required on ChromeOS so that paste events reach the guest frame.
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(controlled_frame);
  web_contents->Paste();

  EXPECT_EQ("error", content::EvalJs(controlled_frame, "p"));
}

INSTANTIATE_TEST_SUITE_P(/*no prefix*/
                         ,
                         ControlledFrameClipboardFSABypassTest,
                         testing::ValuesIn(
                             GetDefaultDisabledPermissionTestParams()),
                         [](const testing::TestParamInfo<
                             DisabledPermissionTestParam>& info) {
                           return info.param.name;
                         });

class ControlledFrameDisabledPermissionWebAuthnTest
    : public ControlledFramePermissionRequestTestBase {
 protected:
  static constexpr uint8_t kCredentialId[] = {1, 2,  3,  4,  5,  6,  7,  8,
                                              9, 10, 11, 12, 13, 14, 15, 16};

  static constexpr char kCreateScript[] = R"(
(async () => {
  try {
    await navigator.credentials.create({
      publicKey: {
        rp: { id: 'permission-allowed.com', name: 'Test' },
        user: {
          id: new Uint8Array([1, 2, 3, 4]),
          name: 'user@example.com',
          displayName: 'User',
        },
        pubKeyCredParams: [{ type: 'public-key', alg: -7 }],
        challenge: new Uint8Array([1, 2, 3, 4]),
        timeout: 10000,
        userVerification: 'discouraged',
      },
    });
    return 'SUCCESS';
  } catch (e) {
    return `${e.name}: ${e.message}`;
  }
})();
)";

  static constexpr char kGetScript[] = R"(
(async () => {
  try {
    const credId = new Uint8Array(
        [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]);
    await navigator.credentials.get({
      publicKey: {
        challenge: new Uint8Array([1, 2, 3, 4]),
        rpId: 'permission-allowed.com',
        timeout: 10000,
        userVerification: 'discouraged',
        allowCredentials: [{ type: 'public-key', id: credId }],
      },
    });
    return 'SUCCESS';
  } catch (e) {
    return `${e.name}: ${e.message}`;
  }
})();
)";

  static constexpr char kSignalUnknownCredentialScript[] = R"(
(async () => {
  try {
    await PublicKeyCredential.signalUnknownCredential({
      rpId: 'permission-allowed.com',
      credentialId: 'AQIDBAUGBwgJCgsMDQ4PEA',
    });
    return 'SUCCESS';
  } catch (e) {
    return `${e.name}: ${e.message}`;
  }
})();
)";

  std::pair<content::RenderFrameHost*, content::RenderFrameHost*>
  SetUpWebAuthnControlledFrame() {
    DisabledPermissionTestCase test_case;
    test_case.policy_features.insert(
        network::mojom::PermissionsPolicyFeature::kPublicKeyCredentialsCreate);
    test_case.policy_features.insert(
        network::mojom::PermissionsPolicyFeature::kPublicKeyCredentialsGet);

    DisabledPermissionTestParam test_param{
        .name = "PolicyEnabled",
        .policy_features_enabled = true,
        .iwa_expect_success = false,
        .controlled_frame_expect_success = false,
    };
    return SetUpControlledFrame(test_case, test_param);
  }
};

// Calling WebAuthn create, get, signal, and capability APIs inside a Controlled
// Frame should fail or report unavailable by default.
IN_PROC_BROWSER_TEST_F(ControlledFrameDisabledPermissionWebAuthnTest,
                       WebAuthnDisabledByDefault) {
  auto virtual_device_factory =
      std::make_unique<device::test::VirtualFidoDeviceFactory>();
  ASSERT_TRUE(virtual_device_factory->mutable_state()->InjectRegistration(
      kCredentialId, "permission-allowed.com"));
  content::ScopedAuthenticatorEnvironmentForTesting auth_env(
      std::move(virtual_device_factory));

  auto [app_frame, controlled_frame] = SetUpWebAuthnControlledFrame();
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  FocusControlledFrame(app_frame, controlled_frame,
                       /*must_wait_document_focus=*/false);

  EXPECT_EQ(false,
            content::EvalJs(controlled_frame,
                            "PublicKeyCredential."
                            "isUserVerifyingPlatformAuthenticatorAvailable()"));
  EXPECT_EQ(
      false,
      content::EvalJs(controlled_frame,
                      "PublicKeyCredential.isConditionalMediationAvailable()"));
  EXPECT_EQ(true, content::EvalJs(controlled_frame, R"(
(async () => {
  const caps = await PublicKeyCredential.getClientCapabilities();
  const browserCaps = Object.entries(caps)
      .filter(([key]) => !key.startsWith('extension:'))
      .map(([, value]) => value);
  return browserCaps.length > 0 && browserCaps.every((v) => v === false);
})();
)"));

  constexpr char kDisallowedError[] =
      "NotAllowedError: WebAuthn is not allowed in this browsing context.";
  EXPECT_EQ(kDisallowedError, content::EvalJs(controlled_frame, kCreateScript));
  EXPECT_EQ(kDisallowedError, content::EvalJs(controlled_frame, kGetScript));
  EXPECT_EQ(kDisallowedError,
            content::EvalJs(controlled_frame, kSignalUnknownCredentialScript));

  // Verify that a same-origin iframe inside the Controlled Frame is also
  // rejected.
  ASSERT_TRUE(content::ExecJs(controlled_frame, R"(
new Promise((resolve) => {
  const iframe = document.createElement('iframe');
  iframe.src = '/index.html';
  iframe.onload = () => resolve(true);
  document.body.appendChild(iframe);
});
)"));
  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(controlled_frame, 0);
  ASSERT_TRUE(child_frame);
  EXPECT_EQ(kDisallowedError, content::EvalJs(child_frame, kCreateScript));
}

class ControlledFrameWebAuthnKillSwitchDisabledTest
    : public ControlledFrameDisabledPermissionWebAuthnTest {
 public:
  ControlledFrameWebAuthnKillSwitchDisabledTest() {
    feature_list_.InitAndDisableFeature(
        webauthn::features::kWebAuthnDisableInControlledFrame);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Disabling the Controlled Frame WebAuthn kill switch should allow WebAuthn
// requests inside a Controlled Frame to succeed.
IN_PROC_BROWSER_TEST_F(ControlledFrameWebAuthnKillSwitchDisabledTest,
                       WebAuthnAllowedWhenKillSwitchDisabled) {
  auto virtual_device_factory =
      std::make_unique<device::test::VirtualFidoDeviceFactory>();
  ASSERT_TRUE(virtual_device_factory->mutable_state()->InjectRegistration(
      kCredentialId, "permission-allowed.com"));
  content::ScopedAuthenticatorEnvironmentForTesting auth_env(
      std::move(virtual_device_factory));

  auto [app_frame, controlled_frame] = SetUpWebAuthnControlledFrame();
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  FocusControlledFrame(app_frame, controlled_frame,
                       /*must_wait_document_focus=*/false);

  EXPECT_EQ(true, content::EvalJs(
                      controlled_frame,
                      "PublicKeyCredential.isConditionalMediationAvailable()"));
  EXPECT_EQ(true, content::EvalJs(controlled_frame, R"(
(async () => {
  const caps = await PublicKeyCredential.getClientCapabilities();
  return caps.conditionalGet === true && caps.conditionalCreate === true &&
      caps.signalUnknownCredential === true;
})();
)"));

  EXPECT_EQ("SUCCESS", content::EvalJs(controlled_frame, kCreateScript));
  EXPECT_EQ("SUCCESS", content::EvalJs(controlled_frame, kGetScript));
  EXPECT_EQ("SUCCESS",
            content::EvalJs(controlled_frame, kSignalUnknownCredentialScript));
}

}  // namespace controlled_frame
