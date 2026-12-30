/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2002 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "MSWindowsClipboardTests.h"

#include "platform/MSWindowsClipboard.h"
#include "platform/MSWindowsClipboardBitmapConverter.h"
#include "platform/MSWindowsUserClipboard.h"

#include "deskflow/FileClipboardBundle.h"
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtEndian>
#include <cstring>
#include <shellapi.h>
#include <shlobj.h>

void MSWindowsClipboardTests::initTestCase()
{
  m_log.setFilter(LogLevel::Level::Verbose);

  MSWindowsClipboard clipboard(NULL);

  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
}

void MSWindowsClipboardTests::cleanupTestCase()
{
  initTestCase();
}

void MSWindowsClipboardTests::emptyUnusedClipboard()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.emptyUnowned());
}

void MSWindowsClipboardTests::emptyOpenCalled()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
}

void MSWindowsClipboardTests::emptySingleFormat()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));

  clipboard.add(IClipboard::Format::Text, m_testString);
  QVERIFY(clipboard.empty());
  QVERIFY(!clipboard.has(IClipboard::Format::Text));
}

void MSWindowsClipboardTests::addValue()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));

  clipboard.add(IClipboard::Format::Text, m_testString);
  QCOMPARE(clipboard.get(IClipboard::Format::Text), m_testString);
}

void MSWindowsClipboardTests::replaceValue()
{
  using enum IClipboard::Format;

  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));

  clipboard.add(Text, m_testString);
  clipboard.add(Text, m_testString2);

  QCOMPARE(clipboard.get(Text), m_testString2);
}

void MSWindowsClipboardTests::openTimeIsOne()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(1));
}

void MSWindowsClipboardTests::closeIsOpen()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(1));
  clipboard.close();
}

void MSWindowsClipboardTests::getTimeOpenWithNoEmpty()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(1));
  // this behavior is different to that of Clipboard which only
  // returns the value passed into open(t) after empty() is called.
  QCOMPARE(clipboard.getTime(), 1);
}

void MSWindowsClipboardTests::getTimeOpenAndEmpty()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(1));
  QVERIFY(clipboard.empty());
  QCOMPARE(clipboard.getTime(), 1);
}

void MSWindowsClipboardTests::has_withFormatAdded()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());

  clipboard.add(IClipboard::Format::Text, m_testString);
  QVERIFY(clipboard.has(IClipboard::Format::Text));
}

void MSWindowsClipboardTests::has_withNoFormatAdded()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
  QCOMPARE(clipboard.get(IClipboard::Format::Text), "");
}

void MSWindowsClipboardTests::getNonEmptyText()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());

  clipboard.add(IClipboard::Format::Text, m_testString);
  QCOMPARE(clipboard.get(IClipboard::Format::Text), m_testString);
}

void MSWindowsClipboardTests::isOwnedByDeskflow()
{
  MSWindowsClipboard clipboard(NULL);
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.isOwnedByDeskflow());
}

void MSWindowsClipboardTests::normalisesMalformedMacBitmap()
{
  // A 1x1 top-down macOS DIB that incorrectly declares a V5 header.
  constexpr qsizetype headerSize = sizeof(BITMAPINFOHEADER);
  std::string dib(headerSize + 4, '\0');
  auto *raw = reinterpret_cast<quint8 *>(&dib[0]);
  qToLittleEndian<quint32>(sizeof(BITMAPV5HEADER), raw); // claims V5 but only has an INFOHEADER
  qToLittleEndian<quint32>(1, raw + 4);
  qToLittleEndian<quint32>(-1, raw + 8);
  qToLittleEndian<quint16>(1, raw + 12);
  qToLittleEndian<quint16>(32, raw + 14);
  qToLittleEndian<quint32>(BI_BITFIELDS, raw + 16);
  raw[headerSize + 3] = 0xff;

  MSWindowsClipboardBitmapConverter converter;
  const auto handle = converter.fromIClipboard(dib);
  QVERIFY(handle != nullptr);
  QCOMPARE(GlobalSize(handle), SIZE_T(headerSize + 4));
  const auto *result = static_cast<const quint8 *>(GlobalLock(handle));
  QVERIFY(result != nullptr);
  QCOMPARE(qFromLittleEndian<quint32>(result), quint32(headerSize));
  QCOMPARE(qFromLittleEndian<quint32>(result + 16), quint32(BI_RGB));
  QCOMPARE(result[headerSize + 3], quint8(0xff));
  GlobalUnlock(handle);
  GlobalFree(handle);
}

void MSWindowsClipboardTests::preservesHealthyMacV5Bitmap()
{
  // A complete 1x1 top-down macOS V5 DIB with BGRA colour masks and one pixel.
  constexpr qsizetype headerSize = sizeof(BITMAPV5HEADER);
  std::string dib(headerSize + 4, '\0');
  auto *raw = reinterpret_cast<quint8 *>(&dib[0]);
  qToLittleEndian<quint32>(headerSize, raw);
  qToLittleEndian<quint32>(1, raw + 4);
  qToLittleEndian<quint32>(-1, raw + 8);
  qToLittleEndian<quint16>(1, raw + 12);
  qToLittleEndian<quint16>(32, raw + 14);
  qToLittleEndian<quint32>(BI_BITFIELDS, raw + 16);
  qToLittleEndian<quint32>(0x00ff0000, raw + 40);
  qToLittleEndian<quint32>(0x0000ff00, raw + 44);
  qToLittleEndian<quint32>(0x000000ff, raw + 48);
  qToLittleEndian<quint32>(0xff000000, raw + 52);
  raw[headerSize] = 0x12;
  raw[headerSize + 1] = 0x34;
  raw[headerSize + 2] = 0x56;
  raw[headerSize + 3] = 0x78;

  MSWindowsClipboardBitmapConverter converter;
  const auto handle = converter.fromIClipboard(dib);
  QVERIFY(handle != nullptr);
  QCOMPARE(GlobalSize(handle), SIZE_T(dib.size()));
  const auto *result = static_cast<const char *>(GlobalLock(handle));
  QVERIFY(result != nullptr);
  QCOMPARE(std::string(result, GlobalSize(handle)), dib);
  GlobalUnlock(handle);
  GlobalFree(handle);
}

void MSWindowsClipboardTests::nativeFileClipboardRoundTrip()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const auto path = dir.filePath(QStringLiteral("sample.png"));
  const QByteArray bytes("PNG\0binary\xff", 11);
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(bytes), bytes.size());
  file.close();
  const auto bundle = deskflow::fileclipboard::pack({path});
  QVERIFY(deskflow::fileclipboard::valid(bundle));
  {
    MSWindowsClipboard clipboard(NULL);
    QVERIFY(clipboard.open(0));
    QVERIFY(clipboard.empty());
    clipboard.add(IClipboard::Format::Files, bundle);
    QVERIFY(clipboard.has(IClipboard::Format::Files));
    QCOMPARE(clipboard.get(IClipboard::Format::Files), bundle);
    clipboard.close();
  }
  {
    MSWindowsClipboard clipboard(NULL);
    QVERIFY(clipboard.open(0));
    QVERIFY(clipboard.has(IClipboard::Format::Files));
    QCOMPARE(clipboard.get(IClipboard::Format::Files), bundle);
    clipboard.close();
  }
}

void MSWindowsClipboardTests::externalFileDropReplacesPreviousClipboard()
{
  // A native file selection made without Deskflow's writer or ownership tag.
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const auto path = dir.filePath(QStringLiteral("external fixture.bin"));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write("a\0b", 3), qint64(3));
  file.close();
  const auto owner = CreateWindowExW(0, L"STATIC", L"Deskflow clipboard test", 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
  QVERIFY(owner != nullptr);
  auto names = path.toStdWString();
  names.append(2, L'\0');
  const auto bytes = names.size() * sizeof(wchar_t);
  const auto memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + bytes);
  QVERIFY(memory != nullptr);
  auto *header = static_cast<DROPFILES *>(GlobalLock(memory));
  QVERIFY(header != nullptr);
  header->pFiles = sizeof(DROPFILES);
  header->fWide = TRUE;
  std::memcpy(reinterpret_cast<char *>(header) + sizeof(DROPFILES), names.data(), bytes);
  GlobalUnlock(memory);
  QVERIFY(OpenClipboard(owner));
  QVERIFY(EmptyClipboard());
  QVERIFY(SetClipboardData(CF_HDROP, memory) != nullptr);
  QVERIFY(CloseClipboard());

  MSWindowsClipboard reader(nullptr);
  QVERIFY(reader.open(0));
  QVERIFY(reader.has(IClipboard::Format::Files));
  QVERIFY(!reader.isOwnedByDeskflow());
  const auto paths = reader.getFilePaths();
  reader.close();
  QCOMPARE(paths.size(), 1);
  QCOMPARE(QFileInfo(paths.front()).canonicalFilePath(), QFileInfo(path).canonicalFilePath());
  const auto bundle = deskflow::fileclipboard::pack(paths);
  QVERIFY(deskflow::fileclipboard::valid(bundle));
  // The same path used inside the interactive user probe must capture an
  // externally published selection as complete bytes, not a path reference.
  const auto captured = deskflow::platform::userclipboard::captureFileSelection();
  QCOMPARE(static_cast<int>(captured.status), static_cast<int>(deskflow::platform::userclipboard::Status::Files));
  QCOMPARE(captured.bundle, bundle);

  MSWindowsClipboard writer(owner);
  QVERIFY(writer.open(0));
  QVERIFY(writer.emptyUnowned());
  writer.add(IClipboard::Format::Text, "previous clipboard");
  writer.close();
  QVERIFY(writer.writeFiles(bundle));
  QVERIFY(reader.open(0));
  QVERIFY(!reader.has(IClipboard::Format::Text));
  QVERIFY(reader.has(IClipboard::Format::Files));
  QVERIFY(reader.isOwnedByDeskflow());
  QCOMPARE(reader.get(IClipboard::Format::Files), bundle);
  QVERIFY(IsClipboardFormatAvailable(RegisterClipboardFormatW(L"Preferred DropEffect")));
  reader.close();
  const auto owned = deskflow::platform::userclipboard::captureFileSelection();
  QCOMPARE(static_cast<int>(owned.status), static_cast<int>(deskflow::platform::userclipboard::Status::Owned));
  DestroyWindow(owner);
}

void MSWindowsClipboardTests::userPublicationSurvivesNativeOwnerExit()
{
  QTemporaryDir source;
  QVERIFY(source.isValid());
  const auto path = source.filePath(QStringLiteral("user stage fixture.bin"));
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write("x\0y", 3), qint64(3));
  file.close();
  const auto bundle = deskflow::fileclipboard::pack({path});
  QVERIFY(deskflow::fileclipboard::valid(bundle));

  const auto paths = deskflow::fileclipboard::materializeForUserPublication(bundle);
  QVERIFY(!paths.isEmpty());
  QVERIFY(MSWindowsClipboard::writeUserFilePaths(paths, GetClipboardSequenceNumber()));

  // The temporary native owner window is already destroyed. Both the
  // published file formats and the actual staged contents must remain usable.
  MSWindowsClipboard reader(nullptr);
  QVERIFY(reader.open(0));
  QVERIFY(reader.has(IClipboard::Format::Files));
  QVERIFY(reader.isOwnedByDeskflow());
  QCOMPARE(reader.get(IClipboard::Format::Files), bundle);
  reader.close();

  // Remove only this test's own staging directory.
  QCOMPARE(deskflow::fileclipboard::pack(paths), bundle);
  deskflow::fileclipboard::finishUserPublication(paths, false);
  QVERIFY(!QFileInfo::exists(paths.front()));
}

QTEST_MAIN(MSWindowsClipboardTests)
