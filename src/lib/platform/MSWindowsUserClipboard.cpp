/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */
#include "platform/MSWindowsUserClipboard.h"

#include "base/Log.h"
#include "deskflow/FileClipboardBundle.h"
#include "platform/MSWindowsClipboard.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <shellapi.h>
#include <UserEnv.h>
#include <Wtsapi32.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <iterator>
#include <thread>
#include <utility>
#include <vector>

namespace deskflow::platform::userclipboard {
namespace {
struct Handle
{
  explicit Handle(HANDLE handle = nullptr) : value(handle) {}
  Handle(const Handle &) = delete;
  Handle &operator=(const Handle &) = delete;
  ~Handle() { close(); }

  void close()
  {
    if (value && value != INVALID_HANDLE_VALUE)
      CloseHandle(value);
    value = nullptr;
  }
  explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
  HANDLE value;
};

struct ClipboardLock
{
  ClipboardLock()
  {
    for (int i = 0; i < 10 && !opened; ++i) {
      opened = OpenClipboard(nullptr) != FALSE;
      if (!opened)
        Sleep(10);
    }
  }
  ~ClipboardLock() { close(); }
  void close()
  {
    if (opened) {
      CloseClipboard();
      opened = false;
    }
  }
  bool opened = false;
};

struct Attributes
{
  Attributes()
  {
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    if (size == 0)
      return;
    // Force sufficient alignment for the opaque Windows attribute structure.
    storage.resize((size + sizeof(void *) - 1) / sizeof(void *));
    auto *candidate = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (InitializeProcThreadAttributeList(candidate, 1, 0, &size))
      list = candidate;
  }
  ~Attributes()
  {
    if (list)
      DeleteProcThreadAttributeList(list);
  }
  std::vector<void *> storage;
  LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;
};

bool isLocalSystem()
{
  HANDLE raw = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw))
    return false;
  Handle token(raw);
  alignas(TOKEN_USER) std::array<BYTE, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> buffer{};
  DWORD used = 0;
  if (!GetTokenInformation(token.value, TokenUser, buffer.data(), static_cast<DWORD>(buffer.size()), &used))
    return false;
  return IsWellKnownSid(reinterpret_cast<TOKEN_USER *>(buffer.data())->User.Sid, WinLocalSystemSid) != FALSE;
}

bool interactiveDesktop()
{
  const HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
  if (!desk)
    return false;
  wchar_t name[256]{};
  DWORD used = 0;
  const bool ok = GetUserObjectInformationW(desk, UOI_NAME, name, sizeof(name), &used) != FALSE &&
                  _wcsicmp(name, L"Default") == 0;
  CloseDesktop(desk);
  return ok;
}

bool writeBytes(HANDLE pipe, const char *data, size_t size)
{
  while (size > 0) {
    DWORD written = 0;
    const auto chunk = static_cast<DWORD>((std::min)(size, size_t{64 * 1024}));
    if (!WriteFile(pipe, data, chunk, &written, nullptr) || written == 0)
      return false;
    data += written;
    size -= written;
  }
  return true;
}

Result decodeResponse(std::string output)
{
  if (output.empty())
    return {Status::Retry, {}};
  const auto status = static_cast<Status>(static_cast<uint8_t>(output.front()));
  output.erase(0, 1);
  if (status == Status::Files) {
    if (!fileclipboard::valid(output))
      return {Status::Retry, {}};
    return {status, std::move(output)};
  }
  if (output.empty() && (status == Status::NoFiles || status == Status::Retry ||
                         status == Status::Invalid || status == Status::Owned || status == Status::Published))
    return {status, {}};
  return {Status::Retry, {}};
}
} // namespace

Result captureFileSelection()
{
  ClipboardLock lock;
  if (!lock.opened)
    return {Status::Retry, {}};

  // A remote application's own published clipboard is never sent back.
  const auto ownership = RegisterClipboardFormatW(L"Deskflow Ownership");
  if (ownership && IsClipboardFormatAvailable(ownership))
    return {Status::Owned, {}};
  if (!IsClipboardFormatAvailable(CF_HDROP))
    return {Status::NoFiles, {}};

  const auto owner = GetClipboardOwner();
  const auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
  if (!drop)
    return {Status::Retry, {}};
  const UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
  if (count == 0)
    return {Status::Retry, {}};
  if (count > fileclipboard::kMaxFiles)
    return {Status::Invalid, {}};

  QStringList paths;
  for (UINT i = 0; i < count; ++i) {
    const auto length = DragQueryFileW(drop, i, nullptr, 0);
    if (!length || length > 32767)
      return {Status::Invalid, {}};
    std::wstring path(length + 1, L'\0');
    if (DragQueryFileW(drop, i, path.data(), length + 1) != length)
      return {Status::Retry, {}};
    paths.append(QString::fromWCharArray(path.data(), length));
  }

  lock.close();
  const auto sequence = GetClipboardSequenceNumber();
  if (owner != GetClipboardOwner())
    return {Status::Retry, {}};
  // Both path enumeration and file I/O occur with the logged-on user's
  // privileges. The SYSTEM parent must not open user-supplied paths.
  auto bundle = fileclipboard::pack(paths);
  if (sequence != GetClipboardSequenceNumber() || owner != GetClipboardOwner())
    return {Status::Retry, {}};
  if (bundle.empty())
    return {Status::Invalid, {}};
  return {Status::Files, std::move(bundle)};
}

int runProbe()
{
  // The private mode must never read and emit a bundle as LocalSystem.
  const auto result = isLocalSystem() ? Result{Status::Retry, {}} : captureFileSelection();
  const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
  if (!output || output == INVALID_HANDLE_VALUE)
    return 1;
  const char status = static_cast<char>(result.status);
  if (!writeBytes(output, &status, 1))
    return 1;
  if (result.status == Status::Files && !writeBytes(output, result.bundle.data(), result.bundle.size()))
    return 1;
  return 0;
}

int runPublish()
{
  // Read bounded, validated bytes from the inherited pipe and stage them with
  // the interactive user's environment/token. No SYSTEM temporary directory.
  const auto sequence = GetClipboardSequenceNumber();
  Status status = Status::Retry;
  if (!isLocalSystem()) {
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    std::string bundle;
    std::array<char, 64 * 1024> buffer{};
    bool finished = false;
    if (input && input != INVALID_HANDLE_VALUE) {
      for (;;) {
        DWORD size = 0;
        if (!ReadFile(input, buffer.data(), static_cast<DWORD>(buffer.size()), &size, nullptr)) {
          finished = GetLastError() == ERROR_BROKEN_PIPE;
          break;
        }
        if (size == 0) {
          finished = true;
          break;
        }
        if (size > fileclipboard::kMaxBundleBytes - bundle.size())
          break;
        bundle.append(buffer.data(), size);
      }
    }
    if (finished && fileclipboard::valid(bundle)) {
      const auto paths = fileclipboard::materializeForUserPublication(bundle);
      if (!paths.isEmpty()) {
        const bool published = MSWindowsClipboard::writeUserFilePaths(paths, sequence);
        fileclipboard::finishUserPublication(paths, published);
        status = published ? Status::Published : Status::Retry;
      } else {
        status = Status::Invalid;
      }
    } else {
      status = Status::Invalid;
    }
  }
  const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
  const char code = static_cast<char>(status);
  return output && output != INVALID_HANDLE_VALUE && writeBytes(output, &code, 1) ? 0 : 1;
}

namespace {
Result runInteractiveChild(bool publish, std::string_view bundle)
{
  // Desktop mode already sees the real user clipboard. Only service mode needs
  // a separate lower-privilege process, and never on the secure logon desktop.
  static const bool system = isLocalSystem();
  DWORD session = 0;
  if (!system)
    return {Status::NotRequired, {}};
  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) || session == 0 || !interactiveDesktop())
    return {publish ? Status::Retry : Status::NotRequired, {}};

  const auto originalSequence = GetClipboardSequenceNumber();
  const auto originalOwner = GetClipboardOwner();
  HANDLE rawToken = nullptr;
  if (!WTSQueryUserToken(session, &rawToken)) {
    LOG_WARN("could not acquire the interactive session token for file clipboard: %lu", GetLastError());
    return {Status::Retry, {}};
  }
  Handle token(rawToken);

  // The core and helper live in the same session. Only the explicitly
  // listed local pipe and NUL handles are inherited, not service handles.
  SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE rawRead = nullptr, rawWrite = nullptr;
  if (!CreatePipe(&rawRead, &rawWrite, &sa, 0))
    return {Status::Retry, {}};
  Handle read(rawRead), write(rawWrite);
  if (!SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0))
    return {Status::Retry, {}};
  Handle inputRead, inputWrite;
  if (publish) {
    if (!CreatePipe(&inputRead.value, &inputWrite.value, &sa, 0) ||
        !SetHandleInformation(inputWrite.value, HANDLE_FLAG_INHERIT, 0))
      return {Status::Retry, {}};
  }
  Handle nul(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
  if (!nul)
    return {Status::Retry, {}};

  Attributes attributes;
  if (!attributes.list)
    return {Status::Retry, {}};
  HANDLE inherited[] = {write.value, nul.value, inputRead.value};
  const size_t inheritedSize = sizeof(HANDLE) * (publish ? 3 : 2);
  if (!UpdateProcThreadAttribute(attributes.list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                 inheritedSize, nullptr, nullptr))
    return {Status::Retry, {}};

  wchar_t executable[32768]{};
  const DWORD length = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
  if (!length || length >= std::size(executable))
    return {Status::Retry, {}};
  // No shell, no user-controlled command or arguments, and an exact known
  // executable. Core handles the private flag before normal app/IPC startup.
  std::wstring command = L"\"";
  command.append(executable, length);
  command += publish ? L"\" --clipboard-file-publish" : L"\" --clipboard-file-probe";
  wchar_t desktop[] = L"winsta0\\Default";
  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.lpDesktop = desktop;
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = publish ? inputRead.value : nul.value;
  startup.StartupInfo.hStdError = nul.value;
  startup.StartupInfo.hStdOutput = write.value;
  startup.lpAttributeList = attributes.list;

  LPVOID environment = nullptr;
  if (!CreateEnvironmentBlock(&environment, token.value, FALSE))
    return {Status::Retry, {}};
  PROCESS_INFORMATION info{};
  const BOOL started = CreateProcessAsUserW(token.value, executable, command.data(), nullptr, nullptr, TRUE,
      EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
      environment, nullptr, &startup.StartupInfo, &info);
  const auto startError = GetLastError();
  DestroyEnvironmentBlock(environment);
  if (!started) {
    LOG_WARN("could not start the interactive file clipboard reader: %lu", startError);
    return {Status::Retry, {}};
  }
  Handle process(info.hProcess), thread(info.hThread);
  write.close();
  inputRead.close();
  nul.close();

  // Feed a publication on a separate thread while the parent enforces the
  // child deadline and drains its response. A timed-out/terminated child
  // closes its input reader and unblocks the writer.
  std::thread writer;
  if (publish) {
    try {
      writer = std::thread([&]() {
        writeBytes(inputWrite.value, bundle.data(), bundle.size());
        inputWrite.close();
      });
    } catch (...) {
      TerminateProcess(process.value, 1);
      return {Status::Retry, {}};
    }
  }

  // Drain the pipe while the child runs (waiting first would deadlock for a
  // large bundle). Bound both memory and the time allowed to a file read.
  std::string output;
  std::array<char, 64 * 1024> buffer{};
  const auto deadline = GetTickCount64() + 15000;
  bool finished = false;
  while (GetTickCount64() < deadline) {
    DWORD available = 0;
    if (!PeekNamedPipe(read.value, nullptr, 0, nullptr, &available, nullptr)) {
      const auto pipeError = GetLastError();
      if (pipeError == ERROR_BROKEN_PIPE && WaitForSingleObject(process.value, 50) == WAIT_OBJECT_0)
        finished = true;
      if (finished || pipeError != ERROR_BROKEN_PIPE)
        break;
      continue;
    }
    if (available == 0) {
      if (WaitForSingleObject(process.value, 10) == WAIT_OBJECT_0) {
        // The child can write its final status between our initial peek and
        // the wait completing. Drain the response after exit as well; a
        // successful one-byte publication must not be mistaken for failure.
        DWORD remaining = 0;
        if (PeekNamedPipe(read.value, nullptr, 0, nullptr, &remaining, nullptr) && remaining != 0)
          continue;
        finished = true;
        break;
      }
      continue;
    }
    const auto chunk = (std::min)(available, static_cast<DWORD>(buffer.size()));
    DWORD received = 0;
    if (!ReadFile(read.value, buffer.data(), chunk, &received, nullptr) || received == 0 ||
        received > fileclipboard::kMaxBundleBytes + 1 - output.size())
      break;
    output.append(buffer.data(), received);
  }

  if (!finished) {
    if (WaitForSingleObject(process.value, 0) != WAIT_OBJECT_0)
      TerminateProcess(process.value, 1);
    if (writer.joinable())
      writer.join();
    LOG_WARN("interactive file clipboard helper failed or timed out");
    return {Status::Retry, {}};
  }
  if (writer.joinable())
    writer.join();
  DWORD code = 1;
  if (!GetExitCodeProcess(process.value, &code) || code != 0) {
    LOG_WARN("interactive file clipboard helper exited unsuccessfully: %lu", code);
    return {Status::Retry, {}};
  }

  if (!publish && ((originalSequence && originalSequence != GetClipboardSequenceNumber()) ||
                   originalOwner != GetClipboardOwner()))
    return {Status::Retry, {}};
  if (output.empty()) {
    LOG_WARN("interactive file clipboard helper returned no response");
    return {Status::Retry, {}};
  }
  return decodeResponse(std::move(output));
}
} // namespace

Result probeFromSystemCore()
{
  return runInteractiveChild(false, {});
}

Status publishFromSystemCore(std::string_view bundle)
{
  if (!fileclipboard::valid(bundle))
    return Status::Invalid;
  return runInteractiveChild(true, bundle).status;
}

} // namespace deskflow::platform::userclipboard
