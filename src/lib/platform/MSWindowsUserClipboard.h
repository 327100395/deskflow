/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace deskflow::platform::userclipboard {

inline constexpr char kProbeArgument[] = "--clipboard-file-probe";
inline constexpr char kPublishArgument[] = "--clipboard-file-publish";

enum class Status : uint8_t
{
  NotRequired, // not a SYSTEM core, or not the interactive desktop
  NoFiles,
  Files,
  Retry,
  Invalid,
  Owned,
  Published
};

struct Result
{
  Status status = Status::Retry;
  std::string bundle;
};

// Called by the existing core on a native clipboard update. Only an interactive
// SYSTEM core starts the restricted user-context child.
Result probeFromSystemCore();
// Publish received file bytes as the logged-on user, never SYSTEM.
Status publishFromSystemCore(std::string_view bundle);

// Read a native file selection in the current user context. No contents or paths
// are logged, and regular-file validation is identical to direct desktop mode.
Result captureFileSelection();

// Private one-shot mode, before normal core startup or its single-instance IPC.
int runProbe();
int runPublish();

} // namespace deskflow::platform::userclipboard
