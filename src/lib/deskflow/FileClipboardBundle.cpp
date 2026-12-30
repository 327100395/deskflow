/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */
#include "deskflow/FileClipboardBundle.h"
#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>
#include <QUrl>
#include <memory>
#include <mutex>
#include <vector>

namespace deskflow::fileclipboard {
namespace {
constexpr std::string_view magic = "DFB1";

void write32(std::string &data, uint32_t value)
{
  for (int shift = 24; shift >= 0; shift -= 8)
    data.push_back(static_cast<char>((value >> shift) & 255));
}

bool read32(std::string_view &data, uint32_t &value)
{
  if (data.size() < 4)
    return false;
  value = 0;
  for (int i = 0; i < 4; ++i)
    value = (value << 8) | static_cast<unsigned char>(data[i]);
  data.remove_prefix(4);
  return true;
}

bool safeName(const QString &name)
{
  if (name.isEmpty() || name.size() > 200 || name == "." || name == ".." || name.endsWith('.') || name.endsWith(' ') ||
      name.contains(QChar::Null))
    return false;
  for (const auto ch : name) {
    if (ch.unicode() < 32 || QStringLiteral("/\\:*?\"<>|").contains(ch))
      return false;
  }
  // Do not resolve device names on Windows. No path or alternate stream syntax.
  const auto stem = name.section('.', 0, 0).toUpper().trimmed();
  static const QSet<QString> devices{"CON",  "PRN",  "AUX",  "NUL",  "CONIN$", "CONOUT$", "COM1", "COM2",
                                     "COM3", "COM4", "COM5", "COM6", "COM7",   "COM8",    "COM9", "LPT1",
                                     "LPT2", "LPT3", "LPT4", "LPT5", "LPT6",   "LPT7",    "LPT8", "LPT9"};
  return !devices.contains(stem);
}

template <typename Callback> bool parse(std::string_view data, Callback entry)
{
  if (data.size() > kMaxBundleBytes || !data.starts_with(magic))
    return false;
  data.remove_prefix(magic.size());
  uint32_t count;
  if (!read32(data, count) || count == 0 || count > kMaxFiles)
    return false;
  QSet<QString> names;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t nameSize, fileSize;
    if (!read32(data, nameSize) || nameSize == 0 || nameSize > 800 || nameSize > data.size())
      return false;
    const auto name = QString::fromUtf8(data.data(), nameSize);
    if (name.toUtf8() != QByteArray(data.data(), nameSize) || !safeName(name))
      return false;
    const auto folded = name.normalized(QString::NormalizationForm_C).toCaseFolded();
    if (names.contains(folded))
      return false;
    names.insert(folded);
    data.remove_prefix(nameSize);
    if (!read32(data, fileSize) || fileSize > data.size())
      return false;
    if (!entry(name, data.substr(0, fileSize)))
      return false;
    data.remove_prefix(fileSize);
  }
  return data.empty();
}

QStringList stageFiles(std::string_view bundle, const QString &directory)
{
  QStringList paths;
  if (!parse(bundle, [&](const QString &name, std::string_view bytes) {
        const auto path = QDir(directory).filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
            file.write(bytes.data(), static_cast<qint64>(bytes.size())) != static_cast<qint64>(bytes.size()) ||
            !file.flush())
          return false;
        paths.append(path);
        return true;
      }))
    return {};
  return paths;
}

// The child runs under the interactive user's token/environment, never SYSTEM.
// Use our own temp root and a separate content directory to avoid marker/name
// collisions. Only marked direct subdirectories of the root may be pruned.
QString userStageRoot()
{
  return QDir::temp().filePath(QStringLiteral("deskflow-user-clipboard-v1"));
}

bool ownedUserStage(const QFileInfo &info, const QString &root)
{
  if (!info.isDir() || info.isSymLink() ||
      !info.fileName().startsWith(QStringLiteral("transfer-")) ||
      info.absoluteDir().canonicalPath() != QDir(root).canonicalPath())
    return false;
  const QFileInfo marker(QDir(info.absoluteFilePath()).filePath(QStringLiteral(".deskflow-stage-v1")));
  if (!marker.isFile() || marker.isSymLink())
    return false;
  QFile file(marker.absoluteFilePath());
  return file.open(QIODevice::ReadOnly) && file.read(32) == QByteArrayLiteral("DFB1 user stage");
}
} // namespace

std::string pack(const QStringList &paths)
{
  if (paths.empty() || static_cast<size_t>(paths.size()) > kMaxFiles)
    return {};
  std::string result(magic);
  write32(result, static_cast<uint32_t>(paths.size()));
  for (const auto &path : paths) {
    const QFileInfo info(path);
    const auto name = info.fileName();
    if (!info.isAbsolute() || info.isSymLink() || !info.isFile() || !safeName(name))
      return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
      return {};
    const auto nameBytes = name.toUtf8();
    const auto overhead = result.size() + 8 + static_cast<size_t>(nameBytes.size());
    const auto size = file.size();
    if (overhead > kMaxBundleBytes || size < 0 || static_cast<size_t>(size) > kMaxBundleBytes - overhead)
      return {};
    const auto contents = file.read(size + 1);
    if (contents.size() != size || !file.atEnd())
      return {};
    write32(result, static_cast<uint32_t>(nameBytes.size()));
    result.append(nameBytes.constData(), nameBytes.size());
    write32(result, static_cast<uint32_t>(size));
    result.append(contents.constData(), contents.size());
  }
  return valid(result) ? result : std::string{};
}

bool valid(std::string_view bundle)
{
  return parse(bundle, [](const QString &, std::string_view) { return true; });
}

QStringList materialize(std::string_view bundle)
{
  if (!valid(bundle))
    return {};
  static std::mutex mutex;
  struct Stage
  {
    QByteArray hash;
    QStringList paths;
    std::unique_ptr<QTemporaryDir> dir;
  };
  static std::vector<Stage> directories;
  std::scoped_lock lock(mutex);
  const auto hash = QCryptographicHash::hash(QByteArrayView(bundle.data(), bundle.size()), QCryptographicHash::Sha256);
  for (const auto &stage : directories)
    if (stage.hash == hash)
      return stage.paths;
  // Keep the most recent eight unique bundles available for local paste.
  // Earlier temporary files are removed when a new bundle takes their place.

  auto dir = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/deskflow-clipboard-XXXXXX");
  if (!dir->isValid())
    return {};
  const auto paths = stageFiles(bundle, dir->path());
  if (paths.isEmpty())
    return {};
  if (directories.size() >= 8)
    directories.erase(directories.begin());
  directories.push_back({hash, paths, std::move(dir)});
  return paths;
}

QStringList materializeForUserPublication(std::string_view bundle)
{
  if (!valid(bundle))
    return {};
  const auto root = userStageRoot();
  if (!QDir().mkpath(root) || !QFileInfo(root).isDir() || QFileInfo(root).isSymLink())
    return {};

  QTemporaryDir stage(QDir(root).filePath(QStringLiteral("transfer-XXXXXX")));
  if (!stage.isValid())
    return {};
  const auto content = stage.filePath(QStringLiteral("files"));
  if (!QDir().mkpath(content))
    return {};
  const auto paths = stageFiles(bundle, content);
  if (paths.isEmpty())
    return {};
  QFile marker(stage.filePath(QStringLiteral(".deskflow-stage-v1")));
  if (!marker.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
      marker.write("DFB1 user stage") != 15 || !marker.flush())
    return {};
  marker.close();

  // The clipboard points at these paths after the one-shot helper exits.
  // finishUserPublication retains successful stages and removes failed ones.
  stage.setAutoRemove(false);
  return paths;
}

void finishUserPublication(const QStringList &paths, bool published)
{
  if (paths.isEmpty())
    return;
  const auto root = userStageRoot();
  if (QFileInfo(root).isSymLink())
    return;
  auto content = QFileInfo(paths.front()).absoluteDir();
  if (content.dirName() != QStringLiteral("files") || !content.cdUp())
    return;
  const auto current = QFileInfo(content.absolutePath());
  if (!ownedUserStage(current, root))
    return;
  if (!published) {
    QDir(current.absoluteFilePath()).removeRecursively();
    return;
  }

  // Retain the current and seven most recent older successful stages. Never
  // delete unrelated directories, symlinks, or the newly published selection.
  QDir directory(root);
  const auto stages = directory.entryInfoList({QStringLiteral("transfer-*")},
      QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Time);
  unsigned int retained = 1;
  for (const auto &stage : stages) {
    if (stage.absoluteFilePath() == current.absoluteFilePath() || !ownedUserStage(stage, root))
      continue;
    if (retained < 8) {
      ++retained;
      continue;
    }
    QDir(stage.absoluteFilePath()).removeRecursively();
  }
}

QStringList pathsFromUris(const QByteArray &uriList)
{
  QStringList paths;
  for (auto line : uriList.split('\n')) {
    line = line.trimmed();
    if (line.isEmpty() || line.startsWith('#'))
      continue;
    const auto url = QUrl::fromEncoded(line, QUrl::StrictMode);
    if (!url.isValid() || !url.isLocalFile() || !url.host().isEmpty())
      return {};
    paths.append(url.toLocalFile());
  }
  return paths;
}

QByteArray urisFromPaths(const QStringList &paths)
{
  QByteArray result;
  for (const auto &path : paths)
    result += QUrl::fromLocalFile(path).toEncoded() + "\r\n";
  return result;
}
} // namespace deskflow::fileclipboard
