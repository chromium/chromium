// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/test/test_wayland_server_thread.h"

#include <sys/socket.h>
#include <wayland-server.h>

#include <cstdlib>
#include <memory>
#include <utility>

#include "base/check.h"
#include "base/files/scoped_file.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "ui/ozone/platform/wayland/test/test_gtk_primary_selection.h"
#include "ui/ozone/platform/wayland/test/test_zwp_primary_selection.h"

namespace wl {

namespace {

void handle_client_destroyed(struct wl_listener* listener, void* data) {
  TestServerListener* destroy_listener =
      // SAFETY: wl_container_of is used to calculate the address of the
      // containing TestServerListener struct, which uses unsafe pointer
      // arithmetic. This is valid because `listener` is guaranteed to be
      // contained inside a TestServerListener, which is true because of
      // how handle_client_destroyed is registered, down in
      // TestWaylandServerThread::Start
      UNSAFE_BUFFERS(wl_container_of(listener, /*sample=*/destroy_listener,
                                     /*member=*/listener));
  DCHECK(destroy_listener);
  destroy_listener->test_server->OnClientDestroyed(
      static_cast<struct wl_client*>(data));
}

}  // namespace

void DisplayDeleter::operator()(wl_display* display) {
  wl_display_destroy(display);
}

TestWaylandServerThread::TestWaylandServerThread()
    : TestWaylandServerThread(ServerConfig{}) {}

TestWaylandServerThread::TestWaylandServerThread(const ServerConfig& config)
    : Thread("test_wayland_server"),
      client_destroy_listener_(this),
      config_(config),
      compositor_(config.compositor_version),
      xdg_shell_(config.xdg_shell_version),
      controller_(FROM_HERE) {
  DETACH_FROM_THREAD(thread_checker_);
}

TestWaylandServerThread::~TestWaylandServerThread() {
  // Stop watching the descriptor and destroy the protocol logger and client on
  // the server thread before stopping it. If the server's event loop has not
  // yet processed the closed client socket, destroying `client_` after `Stop()`
  // on the main thread would run resource-destruction WeakPtr callbacks bound
  // to the server thread's sequence.
  auto cleanup_on_server_thread = [](wl::TestWaylandServerThread* server) {
    server->controller_.StopWatchingFileDescriptor();
    if (server->protocol_logger_) {
      wl_protocol_logger_destroy(server->protocol_logger_.ExtractAsDangling());
    }
    if (server->client_) {
      wl_client_destroy(server->client_);
      CHECK(!server->client_);
    }
  };
  if (IsRunning()) {
    RunAndWait(base::BindOnce(cleanup_on_server_thread));
    Stop();
  } else {
    cleanup_on_server_thread(this);
  }
}

bool TestWaylandServerThread::Start() {
  display_.reset(wl_display_create());
  if (!display_)
    return false;
  event_loop_ = wl_display_get_event_loop(display_.get());

  int fd[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fd) < 0)
    return false;
  base::ScopedFD server_fd(fd[0]);
  base::ScopedFD client_fd(fd[1]);

  if (wl_display_init_shm(display_.get()) < 0)
    return false;
  if (!compositor_.Initialize(display_.get())) {
    return false;
  }
  if (!sub_compositor_.Initialize(display_.get()))
    return false;
  if (!viewporter_.Initialize(display_.get()))
    return false;
  if (!alpha_compositing_.Initialize(display_.get()))
    return false;

  if (config_.supports_viewporter_surface_scaling) {
    if (!fractional_scale_manager_.Initialize(display_.get())) {
      return false;
    }
  }

  if (!output_.Initialize(display_.get()))
    return false;

  if (!data_device_manager_.Initialize(display_.get()))
    return false;
  if (!SetupPrimarySelectionManager(config_.primary_selection_protocol)) {
    return false;
  }

  if (config_.supports_tablet) {
    if (!zwp_tablet_manager_.Initialize(display_.get())) {
      return false;
    }
    if (config_.supports_cursor_shape &&
        !wp_cursor_shape_manager_.Initialize(display_.get())) {
      return false;
    }
  }

  if (!seat_.Initialize(display_.get()))
    return false;

  if (!xdg_shell_.Initialize(display_.get()))
    return false;

  if (config_.text_input_type == ZwpTextInputType::kV3) {
    if (!zwp_text_input_manager_v3_.Initialize(display_.get())) {
      return false;
    }
  } else {
    if (!zwp_text_input_manager_v1_.Initialize(display_.get())) {
      return false;
    }
  }
  if (!SetupLinuxDrmSyncobjProtocol(config_.use_linux_drm_syncobj)) {
    return false;
  }
  if (!zwp_linux_dmabuf_v1_.Initialize(display_.get()))
    return false;
  if (!overlay_prioritizer_.Initialize(display_.get()))
    return false;
  if (!wp_pointer_gestures_.Initialize(display_.get()))
    return false;
  if (!xdg_activation_v1_.Initialize(display_.get())) {
    return false;
  }
  if (!xdg_exporter_v2_.Initialize(display_.get())) {
    return false;
  }
  if (!xdg_wm_dialog_v1_.Initialize(display_.get())) {
    return false;
  }
  if (!xdg_toplevel_icon_manager_v1_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_color_management &&
      !wp_color_manager_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_kde_appmenu &&
      !org_kde_kwin_appmenu_manager_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_xdg_toplevel_drag &&
      !xdg_toplevel_drag_manager_v1_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_session_management &&
      !xx_session_manager_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_xdg_session_management &&
      !xdg_session_manager_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_xx_pip && !xx_pip_shell_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_xdg_output &&
      !zxdg_output_manager_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_xdg_decoration &&
      !zxdg_decoration_manager_v1_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_gtk_shell && !gtk_shell1_.Initialize(display_.get())) {
    return false;
  }
  if (config_.supports_pointer_lock) {
    if (!zwp_pointer_constraints_.Initialize(display_.get()) ||
        !zwp_relative_pointer_manager_.Initialize(display_.get())) {
      return false;
    }
  }

  client_ = wl_client_create(display_.get(), server_fd.release());
  if (!client_)
    return false;

  client_destroy_listener_.listener.notify = handle_client_destroyed;
  wl_client_add_destroy_listener(client_, &client_destroy_listener_.listener);

  protocol_logger_ = wl_display_add_protocol_logger(
      display_.get(), TestWaylandServerThread::ProtocolLogger, this);

  // Setup a runloop that will be stopped when the message pump is finally
  // created. This is required as getenv that a libevent calls internally is
  // not thread-safe and may result in very rare crashes.
  base::RunLoop run_loop;

  base::Thread::Options options;
  options.message_pump_factory =
      base::BindRepeating(&TestWaylandServerThread::CreateMessagePump,
                          base::Unretained(this), run_loop.QuitClosure());
  if (!base::Thread::StartWithOptions(std::move(options)))
    return false;

  run_loop.Run();

  setenv("WAYLAND_SOCKET", base::NumberToString(client_fd.release()).c_str(),
         1);

  return true;
}

void TestWaylandServerThread::RunAndWait(
    base::OnceCallback<void(TestWaylandServerThread*)> callback) {
  base::OnceClosure closure =
      base::BindOnce(std::move(callback), base::Unretained(this));
  RunAndWait(std::move(closure));
}

void TestWaylandServerThread::RunAndWait(base::OnceClosure closure) {
  // Allow nestable tasks for dnd tests.
  base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
  task_runner()->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce(&TestWaylandServerThread::DoRun, base::Unretained(this),
                     std::move(closure)),
      run_loop.QuitClosure());
  run_loop.Run();
}

void TestWaylandServerThread::Post(
    base::OnceCallback<void(TestWaylandServerThread*)> callback) {
  base::OnceClosure closure =
      base::BindOnce(std::move(callback), base::Unretained(this));
  Post(std::move(closure));
}

void TestWaylandServerThread::Post(base::OnceClosure closure) {
  task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&TestWaylandServerThread::DoRun,
                     weak_ptr_factory_.GetWeakPtr(), std::move(closure)));
}

MockWpPresentation* TestWaylandServerThread::EnsureAndGetWpPresentation() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (wp_presentation_.resource())
    return &wp_presentation_;
  if (wp_presentation_.Initialize(display_.get()))
    return &wp_presentation_;
  return nullptr;
}

void TestWaylandServerThread::OnClientDestroyed(wl_client* client) {
  if (!client_)
    return;

  DCHECK_EQ(client_, client);
  client_ = nullptr;
}

uint32_t TestWaylandServerThread::GetNextSerial() const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return wl_display_next_serial(display_.get());
}

uint32_t TestWaylandServerThread::GetNextTime() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  static uint32_t timestamp = 0;
  return ++timestamp;
}

bool TestWaylandServerThread::SetupPrimarySelectionManager(
    PrimarySelectionProtocol protocol) {
  switch (protocol) {
    case PrimarySelectionProtocol::kNone:
      return true;
    case PrimarySelectionProtocol::kZwp:
      primary_selection_device_manager_ = CreateTestSelectionManagerZwp();
      break;
    case PrimarySelectionProtocol::kGtk:
      primary_selection_device_manager_ = CreateTestSelectionManagerGtk();
      break;
  }
  return primary_selection_device_manager_->Initialize(display_.get());
}

bool TestWaylandServerThread::SetupLinuxDrmSyncobjProtocol(
    ShouldUseLinuxDrmSyncobjProtocol usage) {
  switch (usage) {
    case wl::ShouldUseLinuxDrmSyncobjProtocol::kNone:
      return true;
    case wl::ShouldUseLinuxDrmSyncobjProtocol::kUse:
      return wp_linux_drm_syncobj_manager_v1_.Initialize(display_.get());
  }
  NOTREACHED();
}

std::unique_ptr<base::MessagePump> TestWaylandServerThread::CreateMessagePump(
    base::OnceClosure closure) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  auto pump = std::make_unique<base::MessagePumpEpoll>();
  pump->WatchFileDescriptor(wl_event_loop_get_fd(event_loop_), true,
                            base::MessagePumpEpoll::WATCH_READ, &controller_,
                            this);
  std::move(closure).Run();
  return std::move(pump);
}

void TestWaylandServerThread::DoRun(base::OnceClosure closure) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  std::move(closure).Run();
  wl_display_flush_clients(display_.get());
}

void TestWaylandServerThread::OnFileCanReadWithoutBlocking(int fd) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  wl_event_loop_dispatch(event_loop_, 0);
  if (display_)
    wl_display_flush_clients(display_.get());
}

void TestWaylandServerThread::OnFileCanWriteWithoutBlocking(int fd) {}

// static
void TestWaylandServerThread::ProtocolLogger(
    void* user_data,
    enum wl_protocol_logger_type direction,
    const struct wl_protocol_logger_message* message) {
  auto* test_server = static_cast<TestWaylandServerThread*>(user_data);
  DCHECK(test_server);
  // All the protocol calls must be made on the correct thread.
  DCHECK_CALLED_ON_VALID_THREAD(test_server->thread_checker_);
}

}  // namespace wl
