/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2011 Nick Bolton
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ClipboardTests.h"

#include "deskflow/Clipboard.h"
#include "deskflow/FileClipboardBundle.h"
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

void ClipboardTests::initTestCase()
{
  m_log.setFilter(LogLevel::Level::Verbose);
}

void ClipboardTests::basicFunction()
{
  Clipboard clipboard;

  std::string actual = clipboard.marshall();
  // seems to return "\0\0\0\0" but EXPECT_EQ can't assert this,
  // so instead, just assert that first char is '\0'.
  QCOMPARE((int)actual[0], 0);

  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
  QCOMPARE(clipboard.getTime(), 0);

  clipboard.close();

  QVERIFY(clipboard.open(1));
  QCOMPARE(clipboard.getTime(), 0);
}

void ClipboardTests::basicText()
{
  using enum IClipboard::Format;

  Clipboard clipboard;
  QVERIFY(clipboard.open(0));
  QVERIFY(!clipboard.has(Text));
  QCOMPARE(clipboard.get(Text), "");

  clipboard.add(Text, kTestString1);
  QVERIFY(clipboard.has(Text));
  QCOMPARE(clipboard.get(Text), kTestString1);

  std::string actual = clipboard.marshall();
  // string contains other data, but 8th char should be kText.
  QCOMPARE(static_cast<char>(Text), actual.at(7));
  QCOMPARE((int)actual[11], kTestString1.length());

  // // marshall closes the clipboard
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());

  clipboard.add(Text, kTestString2);
  QCOMPARE(clipboard.get(Text), kTestString2);
  clipboard.close();
}

void ClipboardTests::longerText()
{
  std::string text;
  text.append("Deskflow is Free and Open Source Software that lets you ");
  text.append("easily share your mouse and keyboard between multiple ");
  text.append("computers, where each computer has it's own display. No ");
  text.append("special hardware is required, all you need is a local area ");
  text.append("network. Deskflow is supported on Windows, Mac OS X and Linux.");

  Clipboard clipboard;
  clipboard.open(0);
  clipboard.add(IClipboard::Format::Text, text);
  clipboard.close();

  std::string actual = clipboard.marshall();

  // 4 asserts here, but that's ok because we're really just asserting 1
  // thing. the 32-bit size value is split into 4 chars. if the size is 287
  // (31 more than the 8-bit max size), the last char "rolls over" to 31
  // (this is caused by a bit-wise & on 0xff and 8-bit truncation). each
  // char before the last stores a bit-shifted version of the number, each
  // 1 more power than the last, which is done by bit-shifting [0] by 24,
  // [1] by 16, [2] by 8 ([3] is not bit-shifted).
  qInfo() << actual;
  QCOMPARE(actual[8], 0);   // 287 >> 24 = 287 / (256^3) = 0
  QCOMPARE(actual[9], 0);   // 287 >> 16 = 287 / (256^2) = 0
  QCOMPARE(actual[10], 1);  // 287 >> 8 = 287 / (256^1) = 1(.121)
  QCOMPARE(actual[11], 31); // 287 - 256 = 31
}

void ClipboardTests::htmlText()
{
  Clipboard clipboard;
  clipboard.open(0);
  clipboard.add(IClipboard::Format::HTML, kTestString1);
  clipboard.close();

  std::string actual = clipboard.marshall();

  // string contains other data, but 8th char should be kHTML.
  QCOMPARE(static_cast<int>(IClipboard::Format::HTML), static_cast<int>(actual.at(7)));
}

void ClipboardTests::dualText()
{
  Clipboard clipboard;
  clipboard.open(0);
  clipboard.add(IClipboard::Format::Text, kTestString1);
  clipboard.add(IClipboard::Format::HTML, kTestString2);
  clipboard.close();

  std::string actual = clipboard.marshall();

  // the number of formats is stored inside the first 4 chars.
  // the writeUInt32 function right-aligns numbers in 4 chars,
  // so if you right align 2, it will be "\0\0\0\2" in a string.
  // we assert that the char at the 4th index is 2 (the number of
  // formats that we've added).
  QCOMPARE((int)actual[3], 2);
}

void ClipboardTests::marshalText()
{
  Clipboard clipboard;
  clipboard.open(0);
  clipboard.add(IClipboard::Format::Text, kTestString1);
  clipboard.close();

  std::string actual = clipboard.marshall();
  // string contains other data, but should end in the string we added.
  QCOMPARE(actual.substr(12), kTestString1);
}

void ClipboardTests::unMarshalText()
{
  Clipboard clipboard;
  std::string data;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)0; // 0 formats added
  clipboard.unmarshall(data, 0);
  clipboard.open(0);

  QVERIFY(!clipboard.has(IClipboard::Format::Text));
  clipboard.close();
}

void ClipboardTests::unMarshalLongerText()
{
  Clipboard clipboard;

  std::string text;
  text.append("Deskflow is Free and Open Source Software that lets you ");
  text.append("easily share your mouse and keyboard between multiple ");
  text.append("computers, where each computer has it's own display. No ");
  text.append("special hardware is required, all you need is a local area ");
  text.append("network. Deskflow is supported on Windows, Mac OS X and Linux.");

  std::string data;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)1; // 1 format added
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)IClipboard::Format::Text;
  data += (char)0;  // 287 >> 24 = 287 / (256^3) = 0
  data += (char)0;  // 287 >> 16 = 287 / (256^2) = 0
  data += (char)1;  // 287 >> 8 = 287 / (256^1) = 1(.121)
  data += (char)31; // 287 - 256 = 31
  data += text;

  clipboard.unmarshall(data, 0);
  clipboard.open(0);
  QCOMPARE(clipboard.get(IClipboard::Format::Text), text);
  clipboard.close();
}

void ClipboardTests::unMarshalTextAndHtml()
{
  Clipboard clipboard;
  std::string data;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)2; // 2 formats added
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)IClipboard::Format::Text;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)14;
  data += kTestString1;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)IClipboard::Format::HTML;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)10;
  data += kTestString2;

  clipboard.unmarshall(data, 0);
  clipboard.open(0);
  QCOMPARE(clipboard.get(IClipboard::Format::Text), kTestString1);
  QCOMPARE(clipboard.get(IClipboard::Format::HTML), kTestString2);
  clipboard.close();
}

void ClipboardTests::equalClipboards()
{
  Clipboard clipboard1;
  clipboard1.open(0);
  clipboard1.add(IClipboard::Format::Text, kTestString1);
  clipboard1.close();

  Clipboard clipboard2;
  Clipboard::copy(&clipboard2, &clipboard1);

  clipboard2.open(0);
  QCOMPARE(clipboard2.get(IClipboard::Format::Text), kTestString1);
  clipboard2.close();
}

namespace {
class UnavailableClipboard : public IClipboard
{
public:
  bool open(Time) const override
  {
    return false;
  }
  void close() const override
  {
    QFAIL("close called without successful open");
  }
  bool empty() override
  {
    return false;
  }
  void add(Format, const std::string &) override
  {
  }
  Time getTime() const override
  {
    return 0;
  }
  bool has(Format) const override
  {
    return false;
  }
  std::string get(Format) const override
  {
    return {};
  }
};
} // namespace

void ClipboardTests::failedSourceLeavesDestinationUnchanged()
{
  Clipboard destination;
  QVERIFY(destination.open(0));
  destination.add(IClipboard::Format::Text, kTestString1);
  destination.close();
  UnavailableClipboard source;
  QVERIFY(!Clipboard::copy(&destination, &source));
  QVERIFY(destination.open(0));
  QCOMPARE(destination.get(IClipboard::Format::Text), kTestString1);
  destination.close();
}

void ClipboardTests::fileBundleRoundTrip()
{
  QTemporaryDir source;
  QVERIFY(source.isValid());
  const auto path = source.filePath("unknown.fixture");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  const QByteArray bytes("A\0B", 3);
  QCOMPARE(file.write(bytes), qint64(3));
  file.close();
  const auto bundle = deskflow::fileclipboard::pack({path});
  QVERIFY(deskflow::fileclipboard::valid(bundle));
  QVERIFY(!deskflow::fileclipboard::valid(bundle.substr(0, bundle.size() - 1)));
  QVERIFY(deskflow::fileclipboard::pathsFromUris("https://example.com/file").isEmpty());
  const auto restored = deskflow::fileclipboard::materialize(bundle);
  QCOMPARE(restored.size(), 1);
  QCOMPARE(QFileInfo(restored.front()).fileName(), QString("unknown.fixture"));
  QFile result(restored.front());
  QVERIFY(result.open(QIODevice::ReadOnly));
  QCOMPARE(result.readAll(), bytes);
}

void ClipboardTests::fileCopyReplacesPreviousText()
{
  QTemporaryDir source;
  QVERIFY(source.isValid());
  const auto path = source.filePath("arbitrary.fixture");
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write("A\0B", 3), qint64(3));
  file.close();
  const auto bundle = deskflow::fileclipboard::pack({path});
  QVERIFY(deskflow::fileclipboard::valid(bundle));

  Clipboard outgoing;
  QVERIFY(outgoing.open(0));
  outgoing.add(IClipboard::Format::Files, bundle);
  outgoing.close();
  const auto payload = outgoing.marshall();
  QVERIFY(IClipboard::validMarshalledData(payload));
  Clipboard incoming;
  incoming.unmarshall(payload, 0);
  Clipboard destination;
  QVERIFY(destination.open(0));
  destination.add(IClipboard::Format::Text, kTestString1);
  destination.close();
  QVERIFY(Clipboard::copy(&destination, &incoming));
  QVERIFY(destination.open(0));
  QVERIFY(!destination.has(IClipboard::Format::Text));
  QVERIFY(destination.has(IClipboard::Format::Files));
  QCOMPARE(destination.get(IClipboard::Format::Files), bundle);
  destination.close();
}

void ClipboardTests::invalidFileCopyPreservesPreviousText()
{
  Clipboard outgoing, destination;
  QVERIFY(outgoing.open(0));
  outgoing.add(IClipboard::Format::Files, "invalid");
  outgoing.close();
  QVERIFY(destination.open(0));
  destination.add(IClipboard::Format::Text, kTestString1);
  destination.close();
  QVERIFY(!Clipboard::copy(&destination, &outgoing));
  QVERIFY(destination.open(0));
  QCOMPARE(destination.get(IClipboard::Format::Text), kTestString1);
  destination.close();
}

QTEST_MAIN(ClipboardTests)
