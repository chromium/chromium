// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/win/rdp_client.h"

#include <windows.h>

#include <oleauto.h>
#include <wrl/client.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/task_environment.h"
#include "base/win/atl.h"
#include "base/win/scoped_com_initializer.h"
#include "base/win/windows_version.h"
#include "build/build_config.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "remoting/base/auto_thread_task_runner.h"
#include "remoting/host/base/screen_resolution.h"
#include "remoting/host/win/rdp_client_window.h"
#include "remoting/host/win/wts_terminal_monitor.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

using testing::_;
using testing::AtMost;
using testing::InvokeWithoutArgs;

namespace remoting {

namespace {

// Default width, height, and dpi of the RDP client window.
const long kDefaultWidth = 1024;
const long kDefaultHeight = 768;
const long kDefaultDpi = 96;

const DWORD kDefaultRdpPort = 3389;

class MockRdpClientEventHandler : public RdpClient::EventHandler {
 public:
  MockRdpClientEventHandler() {}

  MockRdpClientEventHandler(const MockRdpClientEventHandler&) = delete;
  MockRdpClientEventHandler& operator=(const MockRdpClientEventHandler&) =
      delete;

  ~MockRdpClientEventHandler() override {}

  MOCK_METHOD(void, OnRdpConnected, (), (override));
  MOCK_METHOD(void, OnRdpClosed, (), (override));
};

class MockRdpClientWindowEventHandler : public RdpClientWindow::EventHandler {
 public:
  MockRdpClientWindowEventHandler() = default;
  MockRdpClientWindowEventHandler(const MockRdpClientWindowEventHandler&) =
      delete;
  MockRdpClientWindowEventHandler& operator=(
      const MockRdpClientWindowEventHandler&) = delete;
  ~MockRdpClientWindowEventHandler() override = default;

  MOCK_METHOD(void, OnConnected, (), (override));
  MOCK_METHOD(void, OnDisconnected, (), (override));
};

// Enumerates all top-level windows of class "RdpClientWindow" belonging to the
// current thread.
std::vector<HWND> FindRdpClientWindowsOnCurrentThread() {
  std::vector<HWND> windows;
  ::EnumThreadWindows(
      ::GetCurrentThreadId(),
      [](HWND hwnd, LPARAM lparam) -> BOOL {
        std::array<wchar_t, 256> class_name = {};
        const int len = ::GetClassName(hwnd, class_name.data(),
                                       static_cast<int>(class_name.size()));
        if (len > 0 &&
            std::wstring_view(class_name.data(), static_cast<size_t>(len)) ==
                L"RdpClientWindow") {
          reinterpret_cast<std::vector<HWND>*>(lparam)->push_back(hwnd);
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&windows));
  return windows;
}

// a14498c6-7f3b-4e42-9605-6c4a20d53c87
static GUID RdpClientModuleLibid = {
    0xa14498c6,
    0x7f3b,
    0x4e42,
    {0x96, 0x05, 0x6c, 0x4a, 0x20, 0xd5, 0x3c, 0x87}};

class RdpClientModule : public ATL::CAtlModuleT<RdpClientModule> {
 public:
  RdpClientModule();
  ~RdpClientModule() override;

  DECLARE_LIBID(RdpClientModuleLibid)

 private:
  base::win::ScopedCOMInitializer com_initializer_;
};

RdpClientModule::RdpClientModule() {
  AtlAxWinInit();
}

RdpClientModule::~RdpClientModule() {
  AtlAxWinTerm();
  ATL::_pAtlModule = nullptr;
}

// Standard Windows DPI values corresponding to 100%, 125%, 150%, and 200%
// display scale factors.
constexpr int kDpi100Percent = 96;
constexpr int kDpi125Percent = 120;
constexpr int kDpi150Percent = 144;
constexpr int kDpi200Percent = 192;

const webrtc::DesktopSize kMinRdpSize(800, 600);
const webrtc::DesktopSize kVgaLandscape(640, 480);
const webrtc::DesktopSize kFullHdLandscape(1920, 1080);
const webrtc::DesktopSize k4kLandscape(3840, 2160);
const webrtc::DesktopSize k4kPortrait(2160, 3840);
const webrtc::DesktopSize k5kLandscape(5120, 2880);
const webrtc::DesktopSize k5kPortrait(2880, 5120);

ScreenResolution MakeResolution(const webrtc::DesktopSize& size, int dpi) {
  return ScreenResolution(size, webrtc::DesktopVector(dpi, dpi));
}

ScreenResolution MakeResolution(int width, int height, int dpi) {
  return MakeResolution(webrtc::DesktopSize(width, height), dpi);
}

}  // namespace

class RdpClientTest : public testing::Test {
 public:
  RdpClientTest();
  ~RdpClientTest() override;

  void SetUp() override;
  void TearDown() override;

  // Caaled when an RDP connection is established.
  void OnRdpConnected();

  // Tears down |rdp_client_|.
  void CloseRdpClient();

 protected:
  // The ATL module instance required by the ATL code.
  std::unique_ptr<RdpClientModule> module_;

  // Used by RdpClient. The loop is stopped once there are no more references to
  // |task_runner_|.
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI};
  base::RunLoop run_loop_;
  scoped_refptr<AutoThreadTaskRunner> task_runner_;

  // Mocks RdpClient::EventHandler for testing.
  MockRdpClientEventHandler event_handler_;

  // Points to the object being tested.
  std::unique_ptr<RdpClient> rdp_client_;

  // Unique terminal identifier passed to RdpClient.
  std::string terminal_id_;
};

RdpClientTest::RdpClientTest() {}

RdpClientTest::~RdpClientTest() {}

void RdpClientTest::SetUp() {
  // Arrange to run |run_loop_| until no components depend on it.
  task_runner_ = new AutoThreadTaskRunner(
      task_environment_.GetMainThreadTaskRunner(), run_loop_.QuitClosure());

  module_ = std::make_unique<RdpClientModule>();
}

void RdpClientTest::TearDown() {
  EXPECT_TRUE(!rdp_client_);

  module_.reset();
}

void RdpClientTest::OnRdpConnected() {
  uint32_t session_id = WtsTerminalMonitor::LookupSessionId(terminal_id_);

  std::string id;
  EXPECT_TRUE(WtsTerminalMonitor::LookupTerminalId(session_id, &id));
  EXPECT_EQ(id, terminal_id_);

  task_environment_.GetMainThreadTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(&RdpClientTest::CloseRdpClient, base::Unretained(this)));
}

void RdpClientTest::CloseRdpClient() {
  EXPECT_TRUE(rdp_client_);

  rdp_client_.reset();
}

// Creates a loopback RDP connection.
// TODO(crbug.com/41496654): Consistently times out on Windows 11 ARM64.
#if BUILDFLAG(IS_WIN) && defined(ARCH_CPU_ARM64)
#define MAYBE_Basic DISABLED_Basic
#else
#define MAYBE_Basic Basic
#endif
TEST_F(RdpClientTest, MAYBE_Basic) {
  if (base::win::OSInfo::GetInstance()->version() >=
      base::win::Version::WIN11_23H2) {
    GTEST_SKIP() << "https://crbug.com/365126540: Skipping test for WIN11_23H2 "
                    "and greater";
  }
  terminal_id_ = WtsTerminalMonitor::GenerateVirtualTerminalId();

  // An ability to establish a loopback RDP connection depends on many factors
  // including OS SKU and having RDP enabled. Accept both successful connection
  // and a connection error as a successful outcome.
  EXPECT_CALL(event_handler_, OnRdpConnected())
      .Times(AtMost(1))
      .WillOnce(Invoke(this, &RdpClientTest::OnRdpConnected));
  EXPECT_CALL(event_handler_, OnRdpClosed())
      .Times(AtMost(1))
      .WillOnce(InvokeWithoutArgs(this, &RdpClientTest::CloseRdpClient));

  rdp_client_ = std::make_unique<RdpClient>(
      task_runner_, task_runner_,
      ScreenResolution(webrtc::DesktopSize(kDefaultWidth, kDefaultHeight),
                       webrtc::DesktopVector(kDefaultDpi, kDefaultDpi)),
      terminal_id_, kDefaultRdpPort, &event_handler_);
  task_runner_ = nullptr;

  run_loop_.Run();
}

TEST(GetBoundedRdpResolutionTest, WithinBoundsKeepsOriginalDpi) {
  const ScreenResolution kFullHdAt100 =
      MakeResolution(kFullHdLandscape, kDpi100Percent);
  const ScreenResolution kQhdWindowAt150 =
      MakeResolution(2560, 1372, kDpi150Percent);
  const ScreenResolution k4kLandscapeAt200 =
      MakeResolution(k4kLandscape, kDpi200Percent);
  const ScreenResolution k4kPortraitAt200 =
      MakeResolution(k4kPortrait, kDpi200Percent);

  EXPECT_EQ(GetBoundedRdpResolution(kFullHdAt100), kFullHdAt100);
  EXPECT_EQ(GetBoundedRdpResolution(kQhdWindowAt150), kQhdWindowAt150);
  EXPECT_EQ(GetBoundedRdpResolution(k4kLandscapeAt200), k4kLandscapeAt200);
  EXPECT_EQ(GetBoundedRdpResolution(k4kPortraitAt200), k4kPortraitAt200);
}

TEST(GetBoundedRdpResolutionTest, MinimumBoundsAndEvenKeepsDpi) {
  const ScreenResolution kMinAt100 =
      MakeResolution(kMinRdpSize, kDpi100Percent);
  const ScreenResolution kMinAt150 =
      MakeResolution(kMinRdpSize, kDpi150Percent);

  EXPECT_EQ(GetBoundedRdpResolution(ScreenResolution()), kMinAt100);
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(0, 0, kDpi150Percent)),
            kMinAt150);
  EXPECT_EQ(
      GetBoundedRdpResolution(MakeResolution(kVgaLandscape, kDpi100Percent)),
      kMinAt100);
  EXPECT_EQ(
      GetBoundedRdpResolution(MakeResolution(kVgaLandscape, kDpi150Percent)),
      kMinAt150);
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(kMinRdpSize, 72)),
            kMinAt100);
  EXPECT_EQ(GetBoundedRdpResolution(ScreenResolution(
                kFullHdLandscape, webrtc::DesktopVector(kDpi150Percent, 0))),
            MakeResolution(kFullHdLandscape, kDpi150Percent));
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(1921, 1081, kDpi200Percent)),
            MakeResolution(kFullHdLandscape, kDpi200Percent));
}

TEST(GetBoundedRdpResolutionTest, ScalesDownLandscapeTo4KAndScalesDpi) {
  // 16" Retina MacBook window at 2x: 5120x2744 @ 192 -> 3840x2058 @ 144.
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(5120, 2744, kDpi200Percent)),
            MakeResolution(3840, 2058, kDpi150Percent));

  // 6K Pro Display XDR window at 2x: 6016x3258 @ 192 -> 3840x2080 @ 123.
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(6016, 3258, kDpi200Percent)),
            MakeResolution(3840, 2080, 123));

  // 5K 16:9 Studio Display at 2x: 5120x2880 @ 192 -> 3840x2160 @ 144.
  EXPECT_EQ(
      GetBoundedRdpResolution(MakeResolution(k5kLandscape, kDpi200Percent)),
      MakeResolution(k4kLandscape, kDpi150Percent));

  // 16:10 UHD+ laptop at 2x: 3840x2400 @ 192 -> 3456x2160 @ 173
  // (height-limited).
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(3840, 2400, kDpi200Percent)),
            MakeResolution(3456, 2160, 173));

  // Aspect ratio that rounds to an odd width (3283) aligns to 3282 (even), and
  // scales DPI proportionally (192 * 2160 / 2500 -> 166).
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(3800, 2500, kDpi200Percent)),
            MakeResolution(3282, 2160, 166));
}

TEST(GetBoundedRdpResolutionTest, ScalesDownPortraitTo4KAndScalesDpi) {
  // 5K 9:16 portrait display at 2x: 2880x5120 @ 192 -> 2160x3840 @ 144.
  EXPECT_EQ(
      GetBoundedRdpResolution(MakeResolution(k5kPortrait, kDpi200Percent)),
      MakeResolution(k4kPortrait, kDpi150Percent));

  // 10:16 portrait UHD+ display at 2x: 2400x3840 @ 192 -> 2160x3456 @ 173.
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(2400, 3840, kDpi200Percent)),
            MakeResolution(2160, 3456, 173));
}

TEST(GetBoundedRdpResolutionTest, ClampsScaledDpiToMinimum96) {
  const ScreenResolution k4kAt100 =
      MakeResolution(k4kLandscape, kDpi100Percent);

  // 5K at 100% (96 DPI) would scale to 72 DPI, which clamps to 96 DPI.
  EXPECT_EQ(
      GetBoundedRdpResolution(MakeResolution(k5kLandscape, kDpi100Percent)),
      k4kAt100);

  // 5K at 125% (120 DPI) would scale to 90 DPI, which clamps to 96 DPI.
  EXPECT_EQ(
      GetBoundedRdpResolution(MakeResolution(k5kLandscape, kDpi125Percent)),
      k4kAt100);
}

TEST(GetBoundedRdpResolutionTest, ExtremeAspectRatio) {
  // Scaling down to 3840 width yields height < 600 (clamped up to 600) and
  // DPI < 96 (clamped up to 96).
  EXPECT_EQ(GetBoundedRdpResolution(MakeResolution(10000, 500, kDpi200Percent)),
            MakeResolution(k4kLandscape.width(), kMinRdpSize.height(),
                           kDpi100Percent));
}

TEST(GetBoundedRdpDesktopSizeTest, BoundsDimensionsAndHandlesInvalidInputs) {
  EXPECT_TRUE(GetBoundedRdpDesktopSize(100, 0).equals(kMinRdpSize));
  EXPECT_TRUE(GetBoundedRdpDesktopSize(-800, 600).equals(kMinRdpSize));
  EXPECT_TRUE(
      GetBoundedRdpDesktopSize(k5kLandscape.width(), k5kLandscape.height())
          .equals(k4kLandscape));
}

namespace {

constexpr DISPID kDispidOnDisconnected = 4;

HRESULT InvokeNoArgEvent(IDispatch* dispatch, DISPID dispid) {
  DISPPARAMS params = {};
  return dispatch->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT,
                          DISPATCH_METHOD, &params, /*pVarResult=*/nullptr,
                          /*pExcepInfo=*/nullptr, /*puArgErr=*/nullptr);
}

HRESULT InvokeLongArgEvent(IDispatch* dispatch, DISPID dispid, long arg_value) {
  VARIANT arg;
  ::VariantInit(&arg);
  V_VT(&arg) = VT_I4;
  V_I4(&arg) = arg_value;
  DISPPARAMS params = {};
  params.rgvarg = &arg;
  params.cArgs = 1;
  return dispatch->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT,
                          DISPATCH_METHOD, &params, /*pVarResult=*/nullptr,
                          /*pExcepInfo=*/nullptr, /*puArgErr=*/nullptr);
}

class RdpClientWindowTest : public testing::Test {
 public:
  RdpClientWindowTest() = default;
  ~RdpClientWindowTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
    module_ = std::make_unique<RdpClientModule>();
  }

  void TearDown() override {
    EXPECT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
    module_.reset();
  }

 protected:
  static net::IPEndPoint MakeTestEndpoint() {
    // 127.0.0.1 is rejected by MsTscAx, so use a non-listening loopback
    // endpoint to avoid opening a listening socket in HWND lifecycle tests.
    return net::IPEndPoint(net::IPAddress(127, 0, 0, 2), 1);
  }

  static ScreenResolution MakeDefaultResolution() {
    return ScreenResolution(webrtc::DesktopSize(kDefaultWidth, kDefaultHeight),
                            webrtc::DesktopVector(kDefaultDpi, kDefaultDpi));
  }

  static void GetEventsDispatch(RdpClientWindow& window,
                                REFIID riid,
                                void** ppv) {
    IUnknown* sink = window.GetEventsSinkForTesting();
    ASSERT_NE(sink, nullptr);
    ASSERT_HRESULT_SUCCEEDED(sink->QueryInterface(riid, ppv));
  }

  // The ATL module instance required by the ATL code.
  std::unique_ptr<RdpClientModule> module_;

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::MainThreadType::UI};
};

}  // namespace

TEST_F(RdpClientWindowTest, ConnectCreatesHiddenWindowWithActiveXChild) {
  testing::NiceMock<MockRdpClientWindowEventHandler> handler;
  RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
  ASSERT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());

  ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

  std::vector<HWND> windows = FindRdpClientWindowsOnCurrentThread();
  ASSERT_EQ(windows.size(), 1u);
  EXPECT_FALSE(::IsWindowVisible(windows[0]));
  EXPECT_NE(::GetWindow(windows[0], GW_CHILD), nullptr);
}

TEST_F(RdpClientWindowTest, ConnectFailsCleanlyOnCreateError) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  // Exceeds MsTscAx's WorkDir length limit so put_WorkDir() fails inside
  // OnCreate(), exercising the WM_CREATE returning -1 error path.
  RdpClientWindow window(MakeTestEndpoint(), std::string(1024, 'a'), &handler);

  EXPECT_FALSE(window.Connect(MakeDefaultResolution()));
  EXPECT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
  window.Disconnect();
}

TEST_F(RdpClientWindowTest, SequentialInstancesReuseWindowClass) {
  testing::NiceMock<MockRdpClientWindowEventHandler> handler;
  {
    ASSERT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
    RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
    ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

    std::vector<HWND> windows = FindRdpClientWindowsOnCurrentThread();
    ASSERT_EQ(windows.size(), 1u);
    EXPECT_FALSE(::IsWindowVisible(windows[0]));
  }
  {
    ASSERT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
    RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
    ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

    std::vector<HWND> windows = FindRdpClientWindowsOnCurrentThread();
    ASSERT_EQ(windows.size(), 1u);
    EXPECT_FALSE(::IsWindowVisible(windows[0]));
  }
  EXPECT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
}

TEST_F(RdpClientWindowTest, ConcurrentInstancesHaveIndependentLifecycles) {
  testing::NiceMock<MockRdpClientWindowEventHandler> handler1;
  auto window1 = std::make_unique<RdpClientWindow>(
      MakeTestEndpoint(), "test-terminal-id-1", &handler1);
  ASSERT_TRUE(window1->Connect(MakeDefaultResolution()));

  std::vector<HWND> windows = FindRdpClientWindowsOnCurrentThread();
  ASSERT_EQ(windows.size(), 1u);
  HWND hwnd1 = windows[0];
  EXPECT_FALSE(::IsWindowVisible(hwnd1));
  EXPECT_NE(::GetWindow(hwnd1, GW_CHILD), nullptr);

  testing::NiceMock<MockRdpClientWindowEventHandler> handler2;
  auto window2 = std::make_unique<RdpClientWindow>(
      MakeTestEndpoint(), "test-terminal-id-2", &handler2);
  ASSERT_TRUE(window2->Connect(MakeDefaultResolution()));

  windows = FindRdpClientWindowsOnCurrentThread();
  ASSERT_EQ(windows.size(), 2u);
  ASSERT_TRUE(windows[0] == hwnd1 || windows[1] == hwnd1);
  HWND hwnd2 = windows[0] == hwnd1 ? windows[1] : windows[0];
  ASSERT_NE(hwnd2, hwnd1);
  EXPECT_TRUE(::IsWindow(hwnd1));
  EXPECT_TRUE(::IsWindow(hwnd2));
  EXPECT_FALSE(::IsWindowVisible(hwnd1));
  EXPECT_FALSE(::IsWindowVisible(hwnd2));
  EXPECT_NE(::GetWindow(hwnd1, GW_CHILD), nullptr);
  EXPECT_NE(::GetWindow(hwnd2, GW_CHILD), nullptr);

  window1.reset();
  EXPECT_FALSE(::IsWindow(hwnd1));
  EXPECT_TRUE(::IsWindow(hwnd2));
  windows = FindRdpClientWindowsOnCurrentThread();
  ASSERT_EQ(windows.size(), 1u);
  EXPECT_EQ(windows[0], hwnd2);

  window2.reset();
  EXPECT_FALSE(::IsWindow(hwnd2));
  EXPECT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
}

TEST_F(RdpClientWindowTest, DisconnectRequestsCloseAndNotifiesOnce) {
  base::RunLoop run_loop;
  testing::NiceMock<MockRdpClientWindowEventHandler> handler;
  EXPECT_CALL(handler, OnDisconnected())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  auto window = std::make_unique<RdpClientWindow>(MakeTestEndpoint(),
                                                  "test-terminal-id", &handler);
  ASSERT_TRUE(window->Connect(MakeDefaultResolution()));

  std::vector<HWND> windows = FindRdpClientWindowsOnCurrentThread();
  ASSERT_EQ(windows.size(), 1u);
  HWND hwnd = windows[0];

  window->Disconnect();
  run_loop.Run();

  // WM_CLOSE must not destroy the window via DefWindowProc; the owner destroys
  // RdpClientWindow after OnDisconnected().
  EXPECT_TRUE(::IsWindow(hwnd));

  // Subsequent Disconnect() calls must not deliver OnDisconnected() again.
  window->Disconnect();
  base::RunLoop second_disconnect_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, second_disconnect_loop.QuitClosure());
  second_disconnect_loop.Run();

  window.reset();
  EXPECT_FALSE(::IsWindow(hwnd));
  EXPECT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
}

TEST_F(RdpClientWindowTest, DestroyWhileConnectedCleansUpWindow) {
  testing::NiceMock<MockRdpClientWindowEventHandler> handler;
  auto window = std::make_unique<RdpClientWindow>(MakeTestEndpoint(),
                                                  "test-terminal-id", &handler);
  ASSERT_TRUE(window->Connect(MakeDefaultResolution()));

  std::vector<HWND> windows = FindRdpClientWindowsOnCurrentThread();
  ASSERT_EQ(windows.size(), 1u);
  HWND hwnd = windows[0];

  window.reset();
  EXPECT_FALSE(::IsWindow(hwnd));
  EXPECT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
}

TEST_F(RdpClientWindowTest, EventsSinkDispatchesOnConnected) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  EXPECT_CALL(handler, OnConnected()).Times(1);

  RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
  ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

  Microsoft::WRL::ComPtr<IDispatch> dispatch;
  ASSERT_NO_FATAL_FAILURE(GetEventsDispatch(window, IID_PPV_ARGS(&dispatch)));

  constexpr DISPID kDispidOnConnected = 2;
  EXPECT_HRESULT_SUCCEEDED(
      InvokeNoArgEvent(dispatch.Get(), kDispidOnConnected));
}

TEST_F(RdpClientWindowTest, EventsSinkDispatchesOnDisconnected) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  EXPECT_CALL(handler, OnDisconnected()).Times(1);

  RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
  ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

  Microsoft::WRL::ComPtr<IDispatch> dispatch;
  ASSERT_NO_FATAL_FAILURE(GetEventsDispatch(window, IID_PPV_ARGS(&dispatch)));

  constexpr long kDisconnectReasonLocalNotError = 1;
  EXPECT_HRESULT_SUCCEEDED(InvokeLongArgEvent(
      dispatch.Get(), kDispidOnDisconnected, kDisconnectReasonLocalNotError));
}

TEST_F(RdpClientWindowTest, EventsSinkDispatchesOnDisconnectedWithErrorReason) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  EXPECT_CALL(handler, OnDisconnected()).Times(1);

  RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
  ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

  Microsoft::WRL::ComPtr<IDispatch> dispatch;
  ASSERT_NO_FATAL_FAILURE(GetEventsDispatch(window, IID_PPV_ARGS(&dispatch)));

  constexpr long kDisconnectReasonError = 516;
  EXPECT_HRESULT_SUCCEEDED(InvokeLongArgEvent(
      dispatch.Get(), kDispidOnDisconnected, kDisconnectReasonError));
}

TEST_F(RdpClientWindowTest, EventsSinkDispatchesOnFatalError) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  EXPECT_CALL(handler, OnDisconnected()).Times(1);

  RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
  ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

  Microsoft::WRL::ComPtr<IDispatch> dispatch;
  ASSERT_NO_FATAL_FAILURE(GetEventsDispatch(window, IID_PPV_ARGS(&dispatch)));

  constexpr DISPID kDispidOnFatalError = 10;
  constexpr long kFatalErrorCode = 1;
  EXPECT_HRESULT_SUCCEEDED(
      InvokeLongArgEvent(dispatch.Get(), kDispidOnFatalError, kFatalErrorCode));
}

TEST_F(RdpClientWindowTest, EventsSinkDispatchesOnConfirmClose) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  EXPECT_CALL(handler, OnDisconnected()).Times(1);

  RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
  ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

  Microsoft::WRL::ComPtr<IDispatch> dispatch;
  ASSERT_NO_FATAL_FAILURE(GetEventsDispatch(window, IID_PPV_ARGS(&dispatch)));

  constexpr DISPID kDispidOnConfirmClose = 15;
  VARIANT_BOOL allow_close = VARIANT_FALSE;
  VARIANT arg;
  ::VariantInit(&arg);
  V_VT(&arg) = VT_BYREF | VT_BOOL;
  V_BOOLREF(&arg) = &allow_close;
  DISPPARAMS params = {};
  params.rgvarg = &arg;
  params.cArgs = 1;

  EXPECT_HRESULT_SUCCEEDED(dispatch->Invoke(
      kDispidOnConfirmClose, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD,
      &params, /*pVarResult=*/nullptr, /*pExcepInfo=*/nullptr,
      /*puArgErr=*/nullptr));
  EXPECT_EQ(allow_close, VARIANT_TRUE);
}

TEST_F(RdpClientWindowTest, EventsSinkIgnoresUnknownDispid) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
  ASSERT_TRUE(window.Connect(MakeDefaultResolution()));

  Microsoft::WRL::ComPtr<IDispatch> dispatch;
  ASSERT_NO_FATAL_FAILURE(GetEventsDispatch(window, IID_PPV_ARGS(&dispatch)));

  constexpr DISPID kUnknownDispid = 9999;
  EXPECT_HRESULT_SUCCEEDED(InvokeNoArgEvent(dispatch.Get(), kUnknownDispid));
}

TEST_F(RdpClientWindowTest, EventsSinkIgnoresEventsAfterWindowDestroyed) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  auto window = std::make_unique<RdpClientWindow>(MakeTestEndpoint(),
                                                  "test-terminal-id", &handler);
  ASSERT_TRUE(window->Connect(MakeDefaultResolution()));

  Microsoft::WRL::ComPtr<IDispatch> dispatch;
  ASSERT_NO_FATAL_FAILURE(GetEventsDispatch(*window, IID_PPV_ARGS(&dispatch)));

  window.reset();

  constexpr long kDisconnectReasonLocalNotError = 1;
  EXPECT_HRESULT_SUCCEEDED(InvokeLongArgEvent(
      dispatch.Get(), kDispidOnDisconnected, kDisconnectReasonLocalNotError));
}

TEST_F(RdpClientWindowTest, ConnectInPlaceActivatesControlWithRequestedBounds) {
  constexpr int kWidth = 800;
  constexpr int kHeight = 600;
  constexpr int kDpi = 96;

  testing::NiceMock<MockRdpClientWindowEventHandler> handler;
  RdpClientWindow window(MakeTestEndpoint(), "test-terminal-id", &handler);
  ASSERT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());

  ASSERT_TRUE(window.Connect(MakeResolution(kWidth, kHeight, kDpi)));

  std::vector<HWND> windows = FindRdpClientWindowsOnCurrentThread();
  ASSERT_EQ(windows.size(), 1u);
  HWND hwnd = windows[0];

  HWND host_hwnd = ::GetWindow(hwnd, GW_CHILD);
  ASSERT_NE(host_hwnd, nullptr);

  RECT host_rect;
  ASSERT_TRUE(::GetWindowRect(host_hwnd, &host_rect));
  EXPECT_EQ(host_rect.right - host_rect.left, kWidth);
  EXPECT_EQ(host_rect.bottom - host_rect.top, kHeight);

  HWND control_hwnd = ::GetWindow(host_hwnd, GW_CHILD);
  ASSERT_NE(control_hwnd, nullptr);

  RECT control_rect;
  ASSERT_TRUE(::GetWindowRect(control_hwnd, &control_rect));
  EXPECT_GT(control_rect.right - control_rect.left, 0);
  EXPECT_GT(control_rect.bottom - control_rect.top, 0);
}

TEST_F(RdpClientWindowTest,
       EventsSinkIsNullBeforeConnectAndAfterFailedConnect) {
  testing::StrictMock<MockRdpClientWindowEventHandler> handler;
  // Exceeds MsTscAx's WorkDir length limit so put_WorkDir() fails inside
  // OnCreate(), exercising ActiveX host and event sink cleanup on WM_CREATE
  // failure.
  RdpClientWindow window(MakeTestEndpoint(), std::string(1024, 'a'), &handler);
  EXPECT_EQ(window.GetEventsSinkForTesting(), nullptr);

  EXPECT_FALSE(window.Connect(MakeDefaultResolution()));
  EXPECT_EQ(window.GetEventsSinkForTesting(), nullptr);
  EXPECT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
}

TEST_F(RdpClientWindowTest,
       EventsSinkRemainsAvailableAfterDisconnectUntilDestroyed) {
  base::RunLoop run_loop;
  testing::NiceMock<MockRdpClientWindowEventHandler> handler;
  EXPECT_CALL(handler, OnDisconnected())
      .Times(1)
      .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  auto window = std::make_unique<RdpClientWindow>(MakeTestEndpoint(),
                                                  "test-terminal-id", &handler);
  EXPECT_EQ(window->GetEventsSinkForTesting(), nullptr);

  ASSERT_TRUE(window->Connect(MakeDefaultResolution()));
  IUnknown* sink = window->GetEventsSinkForTesting();
  ASSERT_NE(sink, nullptr);

  window->Disconnect();
  run_loop.Run();

  EXPECT_EQ(window->GetEventsSinkForTesting(), sink);

  window.reset();
  EXPECT_TRUE(FindRdpClientWindowsOnCurrentThread().empty());
}

}  // namespace remoting
