// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_CONFIG_FILE_WATCHER_H_
#define REMOTING_HOST_CONFIG_FILE_WATCHER_H_

#include <optional>

#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "remoting/host/config_watcher.h"

#if BUILDFLAG(IS_WIN)
#include "base/functional/callback.h"
#endif

namespace base {
class CommandLine;
class SingleThreadTaskRunner;
class TimeDelta;
}  // namespace base

namespace remoting {

extern const char kHostConfigSwitchName[];
extern const base::FilePath::CharType kDefaultHostConfigFile[];

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
extern const base::FilePath::CharType kDefaultUnprivilegedConfigFileName[];
#endif

// Resolves the `--host-config` command-line switch when the host is restricted
// to `required_config_path`:
// - If `--host-config` is omitted, returns `required_config_path`.
// - If `--host-config` is present, returns `required_config_path` only if the
//   value matches `required_config_path` exactly and contains no parent
//   directory references (`..`); otherwise logs an error and returns
//   `std::nullopt`.
std::optional<base::FilePath> ResolveRestrictedHostConfigPath(
    const base::CommandLine& cmd_line,
    const base::FilePath& required_config_path);

class ConfigFileWatcherImpl;

class ConfigFileWatcher : public ConfigWatcher {
 public:
  // Creates a configuration file watcher that lives at the |io_task_runner|
  // thread but posts config file updates on on |main_task_runner|.
  ConfigFileWatcher(
      scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
      scoped_refptr<base::SingleThreadTaskRunner> io_task_runner,
      const base::FilePath& config_path);

  ConfigFileWatcher(const ConfigFileWatcher&) = delete;
  ConfigFileWatcher& operator=(const ConfigFileWatcher&) = delete;

  ~ConfigFileWatcher() override;

  // Inherited from ConfigWatcher.
  void Watch(Delegate* delegate) override;

#if BUILDFLAG(IS_WIN)
  // Overrides the delayed-read retry interval (and optional callback invoked
  // on `io_task_runner` whenever a transient-error retry is scheduled) for
  // unit tests. Must be called before `Watch()`.
  void SetRetryOptionsForTesting(
      base::TimeDelta retry_delay,
      base::RepeatingClosure on_retry_scheduled = {});
#endif

 private:
  scoped_refptr<ConfigFileWatcherImpl> impl_;
};

}  // namespace remoting

#endif  // REMOTING_HOST_CONFIG_FILE_WATCHER_H_
