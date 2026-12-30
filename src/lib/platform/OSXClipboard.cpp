/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2004 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/OSXClipboard.h"

#include "arch/ArchException.h"
#include "base/Log.h"
#include "deskflow/FileClipboardBundle.h"
#include "platform/OSXClipboardBMPConverter.h"
#include "platform/OSXClipboardHTMLConverter.h"
#include "platform/OSXClipboardTextConverter.h"
#include "platform/OSXClipboardUTF16Converter.h"
#include "platform/OSXClipboardUTF8Converter.h"
#include "platform/OSXPasteboardPeeker.h"

//
// OSXClipboard
//

OSXClipboard::OSXClipboard() : m_time(0), m_pboard(nullptr)
{
  m_converters.push_back(new OSXClipboardHTMLConverter);
  m_converters.push_back(new OSXClipboardBMPConverter);
  m_converters.push_back(new OSXClipboardUTF8Converter);
  m_converters.push_back(new OSXClipboardUTF16Converter);
  m_converters.push_back(new OSXClipboardTextConverter);

  OSStatus createErr = PasteboardCreate(kPasteboardClipboard, &m_pboard);
  if (createErr != noErr) {
    LOG_WARN("failed to create clipboard reference: error %i", createErr);
    LOG_ERR("unable to connect to pasteboard, clipboard sharing disabled", createErr);
    m_pboard = nullptr;
    return;
  }

  m_lastNativeChangeCount = getClipboardChangeCount();
  OSStatus syncErr = PasteboardSynchronize(m_pboard);
  if (syncErr != noErr) {
    LOG_WARN("failed to syncronize clipboard: error %i", syncErr);
  }
}

OSXClipboard::~OSXClipboard()
{
  clearConverters();
}

bool OSXClipboard::empty()
{
  LOG_DEBUG("emptying clipboard");
  if (m_pboard == nullptr)
    return false;

  OSStatus err = PasteboardClear(m_pboard);
  if (err != noErr) {
    LOG_WARN("failed to clear clipboard: error %i", err);
    return false;
  }

  m_writing = true;
  return true;
}

bool OSXClipboard::synchronize()
{
  if (m_pboard == nullptr)
    return false;

  PasteboardSyncFlags flags = PasteboardSynchronize(m_pboard);
  LOG_VERBOSE("flags: %x", flags);

  // Finder's native change count is authoritative: Carbon notifications can
  // miss file-list changes or report ownership for a different pasteboard
  // client. Own writes are baselined when the write completes.
  const auto count = getClipboardChangeCount();
  if (count >= 0) {
    if (count == m_lastNativeChangeCount)
      return false;
    m_lastNativeChangeCount = count;
    return true;
  }

  if ((flags & kPasteboardModified) && !(flags & kPasteboardClientIsOwner)) {
    return true;
  }
  return false;
}

void OSXClipboard::add(Format format, const std::string &data)
{
  if (m_pboard == nullptr)
    return;

  if (format == Format::Files) {
    writeFiles(data);
    return;
  }
  LOG_DEBUG("add %d bytes to clipboard format: %d", data.size(), format);
  if (format == IClipboard::Format::Text) {
    LOG_DEBUG("format of data to be added to clipboard was kText");
  } else if (format == IClipboard::Format::Bitmap) {
    LOG_DEBUG("format of data to be added to clipboard was kBitmap");
  } else if (format == IClipboard::Format::HTML) {
    LOG_DEBUG("format of data to be added to clipboard was kHTML");
  }

  for (ConverterList::const_iterator index = m_converters.begin(); index != m_converters.end(); ++index) {

    IOSXClipboardConverter *converter = *index;

    // skip converters for other formats
    if (converter->getFormat() == format) {
      std::string osXData = converter->fromIClipboard(data);
      CFStringRef flavorType = converter->getOSXFormat();
      CFDataRef dataRef = CFDataCreate(kCFAllocatorDefault, (uint8_t *)osXData.data(), osXData.size());
      PasteboardItemID itemID = 0;

      if (dataRef) {
        PasteboardPutItemFlavor(m_pboard, itemID, flavorType, dataRef, kPasteboardFlavorNoFlags);

        CFRelease(dataRef);
        LOG_DEBUG("added %d bytes to clipboard format: %d", data.size(), format);
      }
    }
  }
}

bool OSXClipboard::writeFiles(const std::string &bundle)
{
  const auto paths = deskflow::fileclipboard::materialize(bundle);
  if (paths.isEmpty()) {
    LOG_WARN("received file clipboard could not be staged locally");
    return false;
  }
  std::vector<QByteArray> utf8Paths;
  std::vector<const char *> nativePaths;
  utf8Paths.reserve(paths.size());
  nativePaths.reserve(paths.size());
  for (const auto &path : paths)
    utf8Paths.push_back(path.toUtf8());
  for (const auto &path : utf8Paths)
    nativePaths.push_back(path.constData());

  // Do not empty the Carbon pasteboard first; the native writer owns the
  // complete file-list replacement, after staging and validating the paths.
  const auto writtenCount = writeClipboardFilePaths(nativePaths.data(), nativePaths.size(), nullptr);
  m_writing = false;
  if (writtenCount < 0) {
    LOG_WARN("failed to publish received file clipboard to macOS pasteboard");
    return false;
  }
  m_lastNativeChangeCount = writtenCount;
  if (m_pboard)
    PasteboardSynchronize(m_pboard);
  LOG_INFO("published %zu received file(s) to macOS clipboard", nativePaths.size());
  return true;
}

bool OSXClipboard::open(Time time) const
{
  if (m_pboard == nullptr)
    return false;

  LOG_DEBUG("opening clipboard");
  m_time = time;
  return true;
}

void OSXClipboard::close() const
{
  LOG_DEBUG("closing clipboard");
  if (m_writing) {
    m_lastNativeChangeCount = getClipboardChangeCount();
    m_writing = false;
  }
}

IClipboard::Time OSXClipboard::getTime() const
{
  return m_time;
}

bool OSXClipboard::has(Format format) const
{
  if (m_pboard == nullptr)
    return false;

  if (format == Format::Files)
    return clipboardHasFilePaths(nullptr) != 0;
  PasteboardItemID item;
  if (PasteboardGetItemIdentifier(m_pboard, (CFIndex)1, &item) != noErr)
    return false;

  for (ConverterList::const_iterator index = m_converters.begin(); index != m_converters.end(); ++index) {
    IOSXClipboardConverter *converter = *index;
    if (converter->getFormat() == format) {
      PasteboardFlavorFlags flags;
      CFStringRef type = converter->getOSXFormat();

      OSStatus res;

      if ((res = PasteboardGetItemFlavorFlags(m_pboard, item, type, &flags)) == noErr) {
        return true;
      }
    }
  }

  return false;
}

std::string OSXClipboard::get(Format format) const
{
  CFStringRef type;
  PasteboardItemID item;
  std::string result;

  if (m_pboard == nullptr)
    return result;

  if (format == Format::Files) {
    const auto sequence = getClipboardChangeCount();
    const auto nativePaths = copyClipboardFilePaths(nullptr);
    if (!nativePaths)
      return {};
    QStringList paths;
    const auto count = CFArrayGetCount(nativePaths);
    if (count > 0 && static_cast<size_t>(count) <= deskflow::fileclipboard::kMaxFiles) {
      for (CFIndex i = 0; i < count; ++i)
        paths.append(QString::fromCFString(static_cast<CFStringRef>(CFArrayGetValueAtIndex(nativePaths, i))));
    }
    CFRelease(nativePaths);
    auto bundle = deskflow::fileclipboard::pack(paths);
    if (getClipboardChangeCount() != sequence)
      return {}; // a newer copy superseded this file read
    if (bundle.empty())
      LOG_WARN("macOS file clipboard could not be packed (unreadable, unsupported or oversized selection)");
    else
      LOG_INFO("packed %zu macOS clipboard file(s), %zu bytes", static_cast<size_t>(paths.size()), bundle.size());
    return bundle;
  }
  if (PasteboardGetItemIdentifier(m_pboard, (CFIndex)1, &item) != noErr)
    return result;

  // find the converter for the first clipboard format we can handle
  IOSXClipboardConverter *converter = nullptr;
  for (ConverterList::const_iterator index = m_converters.begin(); index != m_converters.end(); ++index) {
    converter = *index;

    PasteboardFlavorFlags flags;
    type = converter->getOSXFormat();

    if (converter->getFormat() == format && PasteboardGetItemFlavorFlags(m_pboard, item, type, &flags) == noErr) {
      break;
    }
    converter = nullptr;
  }

  // if no converter then we don't recognize any formats
  if (converter == nullptr) {
    LOG_DEBUG("unable to find converter for data");
    return result;
  }

  // get the clipboard data.
  CFDataRef buffer = nullptr;
  try {
    OSStatus err = PasteboardCopyItemFlavorData(m_pboard, item, type, &buffer);

    if (err != noErr) {
      throw err;
    }

    result = std::string((char *)CFDataGetBytePtr(buffer), CFDataGetLength(buffer));
  } catch (OSStatus err) {
    LOG_DEBUG("exception thrown in OSXClipboard::get MacError (%d)", err);
  } catch (...) {
    LOG_DEBUG("unknown exception in OSXClipboard::get");
    RETHROW_THREADEXCEPTION
  }

  if (buffer != nullptr)
    CFRelease(buffer);

  return converter->toIClipboard(result);
}

void OSXClipboard::clearConverters()
{
  if (m_pboard == nullptr)
    return;

  for (ConverterList::iterator index = m_converters.begin(); index != m_converters.end(); ++index) {
    delete *index;
  }
  m_converters.clear();
}
