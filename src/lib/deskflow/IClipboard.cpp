/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2004 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/IClipboard.h"

#include "base/Log.h"
#include "deskflow/FileClipboardBundle.h"

#include <assert.h>
#include <utility>
#include <vector>

//
// IClipboard
//

bool IClipboard::validMarshalledData(std::string_view data)
{
  if (data.size() < 4)
    return false;
  const auto count = readUInt32(data.data());
  data.remove_prefix(4);
  if (count > 256)
    return false;
  bool seen[static_cast<int>(Format::TotalFormats)]{};
  for (uint32_t i = 0; i < count; ++i) {
    if (data.size() < 8)
      return false;
    const auto format = readUInt32(data.data());
    const auto size = readUInt32(data.data() + 4);
    data.remove_prefix(8);
    if (size > data.size())
      return false;
    if (format < static_cast<uint32_t>(Format::TotalFormats)) {
      if (seen[format] ||
          (format == static_cast<uint32_t>(Format::Files) && !deskflow::fileclipboard::valid(data.substr(0, size))))
        return false;
      seen[format] = true;
    }
    data.remove_prefix(size);
  }
  return data.empty();
}

void IClipboard::unmarshall(IClipboard *clipboard, const std::string_view &data, Time time)
{
  assert(clipboard != nullptr);

  const char *index = data.data();
  const char *const end = index + data.size();

  if (clipboard->open(time)) {
    // clear existing data
    clipboard->empty();

    if (end - index < 4) {
      LOG_ERR("clipboard unmarshall: truncated header");
      clipboard->close();
      return;
    }
    // read the number of formats
    const uint32_t numFormats = readUInt32(index);
    index += 4;

    // read each format
    for (uint32_t i = 0; i < numFormats; ++i) {
      // need 8 bytes for format id + payload size
      if (end - index < 8) {
        LOG_ERR("clipboard unmarshall: truncated format header at %u/%u", i, numFormats);
        break;
      }
      // get the format id
      auto format = static_cast<IClipboard::Format>(readUInt32(index));
      index += 4;

      // get the size of the format data
      uint32_t size = readUInt32(index);
      index += 4;

      // peer-supplied size must not exceed remaining buffer
      if (size > static_cast<uint32_t>(end - index)) {
        LOG_ERR("clipboard unmarshall: payload size %u exceeds remaining %zd", size, end - index);
        break;
      }

      // save the data if it's a known format.  if either the client
      // or server supports more clipboard formats than the other
      // then one of them will get a format >= TotalFormats here.
      if (format < IClipboard::Format::TotalFormats) {
        clipboard->add(format, std::string(index, size));
      }
      index += size;
    }

    // done
    clipboard->close();
  }
}

std::string IClipboard::marshall(const IClipboard *clipboard)
{
  // return data format:
  // 4 bytes => number of formats included
  // 4 bytes => format enum
  // 4 bytes => clipboard data size n
  // n bytes => clipboard data
  // back to the second 4 bytes if there is another format

  assert(clipboard != nullptr);

  std::string data;
  static const auto totalClipboardFormats = static_cast<int>(Format::TotalFormats);
  std::vector<std::string> formatData;
  formatData.resize(totalClipboardFormats);
  // FIXME -- use current time
  if (clipboard->open(0)) {

    // compute size of marshalled data
    uint32_t size = 4;
    uint32_t numFormats = 0;
    for (uint32_t format = 0; format != totalClipboardFormats; ++format) {
      if (clipboard->has(static_cast<IClipboard::Format>(format))) {
        formatData[format] = clipboard->get(static_cast<IClipboard::Format>(format));
        if (static_cast<Format>(format) == Format::Files && !deskflow::fileclipboard::valid(formatData[format])) {
          clipboard->close();
          return {};
        }
        ++numFormats;
        size += 4 + 4 + (uint32_t)formatData[format].size();
      }
    }

    // allocate space
    data.reserve(size);

    // marshall the data
    writeUInt32(&data, numFormats);
    for (uint32_t format = 0; format != totalClipboardFormats; ++format) {
      if (clipboard->has(static_cast<IClipboard::Format>(format))) {
        writeUInt32(&data, format);
        writeUInt32(&data, (uint32_t)formatData[format].size());
        data += formatData[format];
      }
    }
    clipboard->close();
  }

  return data;
}

bool IClipboard::copy(IClipboard *dst, const IClipboard *src)
{
  assert(dst != nullptr);
  assert(src != nullptr);

  return copy(dst, src, src->getTime());
}

bool IClipboard::copy(IClipboard *dst, const IClipboard *src, Time time)
{
  assert(dst != nullptr);
  assert(src != nullptr);

  // Snapshot the source before touching the destination. In particular a
  // failed native file-list read must not clear a previously valid clipboard.
  if (!src->open(time))
    return false;
  std::vector<std::pair<Format, std::string>> formats;
  for (int32_t format = 0; format != static_cast<int>(Format::TotalFormats); ++format) {
    const auto type = static_cast<Format>(format);
    if (!src->has(type))
      continue;
    auto data = src->get(type);
    if (type == Format::Files && !deskflow::fileclipboard::valid(data)) {
      src->close();
      return false;
    }
    formats.emplace_back(type, std::move(data));
  }
  src->close();

  if (!dst->open(time))
    return false;
  const bool success = dst->empty();
  if (success)
    for (const auto &[type, data] : formats)
      dst->add(type, data);
  dst->close();
  return success;
}

uint32_t IClipboard::readUInt32(const char *buf)
{
  const auto *ubuf = reinterpret_cast<const unsigned char *>(buf);
  return (static_cast<uint32_t>(ubuf[0]) << 24) | (static_cast<uint32_t>(ubuf[1]) << 16) |
         (static_cast<uint32_t>(ubuf[2]) << 8) | static_cast<uint32_t>(ubuf[3]);
}

void IClipboard::writeUInt32(std::string *buf, uint32_t v)
{
  *buf += static_cast<uint8_t>((v >> 24) & 0xff);
  *buf += static_cast<uint8_t>((v >> 16) & 0xff);
  *buf += static_cast<uint8_t>((v >> 8) & 0xff);
  *buf += static_cast<uint8_t>(v & 0xff);
}
