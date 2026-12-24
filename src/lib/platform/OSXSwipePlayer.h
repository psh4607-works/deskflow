// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once

#include "OSXSwipeSettings.h"
#include <CoreGraphics/CoreGraphics.h>
#include <cstring>
#include <mach/mach_time.h>

namespace deskflow::mac {

// Spaces needs both the Dock gesture fields and a matching HID payload.
// This private serialization was verified on macOS 27. Never accept raw HID data over the network.
class SwipePlayer
{
public:
  static CGEventRef createEvent(SwipePhase phase, double fraction)
  {
    auto event = CGEventCreate(nullptr);
    if (!event)
      return nullptr;
    const auto state = static_cast<uint32_t>(phase);
    CGEventSetType(event, static_cast<CGEventType>(30));
    CGEventSetIntegerValueField(event, static_cast<CGEventField>(110), 23);
    CGEventSetIntegerValueField(event, static_cast<CGEventField>(123), 1);
    CGEventSetIntegerValueField(event, static_cast<CGEventField>(132), state);
    CGEventSetDoubleValueField(event, static_cast<CGEventField>(124), fraction);
    const auto base = CGEventCreateData(nullptr, event);
    CFRelease(event);
    if (!base)
      return nullptr;
    constexpr UInt8 version[]{0, 0, 0, 2};
    const bool supported = CFDataGetLength(base) >= 4 && std::memcmp(CFDataGetBytePtr(base), version, 4) == 0;
    auto data = supported ? CFDataCreateMutableCopy(nullptr, 0, base) : nullptr;
    CFRelease(base);
    if (!data)
      return nullptr;

    const auto stamp = mach_absolute_time();
    const bool terminal = phase == SwipePhase::End || phase == SwipePhase::Cancel;
    const auto units = static_cast<int32_t>(fraction * 65536);
    // Native-endian HID records: timestamp, gesture with 16.16 displacement,
    // and an additional velocity record for the release animation.
    const uint32_t words[]{
        static_cast<uint32_t>(stamp),
        static_cast<uint32_t>(stamp >> 32),
        0,
        0,
        0,
        0,
        terminal ? 2u : 1u,
        40,
        23,
        state << 24,
        0,
        0,
        0,
        0,
        0,
        0x30001,
        static_cast<uint32_t>(units),
        28,
        9,
        0,
        1,
        static_cast<uint32_t>(2 * units),
        0,
        0
    };
    const UInt8 header[]{0, static_cast<UInt8>(terminal ? 96 : 68), 0x10, 0x6d};
    CFDataAppendBytes(data, header, sizeof(header));
    CFDataAppendBytes(data, reinterpret_cast<const UInt8 *>(words), header[1]);
    auto result = CGEventCreateFromData(nullptr, data);
    CFRelease(data);
    return result;
  }

  static bool supported()
  {
    if (__builtin_available(macOS 27.0, *)) {
      if (CGPreflightPostEventAccess()) {
        if (auto event = createEvent(SwipePhase::Begin, 0)) {
          CFRelease(event);
          return true;
        }
      }
    }
    return false;
  }

  void play(Swipe swipe)
  {
    using enum SwipePhase;
    if (swipe.progress < -Swipe::scale || swipe.progress > Swipe::scale) {
      cancel();
      return;
    }
    if (swipe.phase == Begin) {
      cancel();
      m_active = post(Begin, 0);
    }
    if (!m_active)
      return;
    if (swipe.phase == Begin || swipe.phase == Change) {
      // Dock measures displacement in half-Spaces. End uses a signed direction.
      constexpr double fullSpace = 2.;
      if (!post(Change, fullSpace * swipe.progress / Swipe::scale))
        cancel();
    } else if (swipe.phase == End && (swipe.progress == Swipe::scale || swipe.progress == -Swipe::scale)) {
      if (post(End, swipe.progress > 0 ? 1 : -1))
        m_active = false;
      else
        cancel();
    } else {
      cancel();
    }
  }

  void cancel()
  {
    if (m_active) {
      post(SwipePhase::Cancel, 0);
      m_active = false;
    }
  }

  ~SwipePlayer()
  {
    cancel();
  }

private:
  static bool post(SwipePhase phase, double fraction)
  {
    auto event = createEvent(phase, fraction);
    if (!event)
      return false;
    CGEventPost(kCGSessionEventTap, event);
    CFRelease(event);
    return true;
  }

  bool m_active = false;
};
} // namespace deskflow::mac
