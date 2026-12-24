// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once

#include <CoreFoundation/CoreFoundation.h>

namespace deskflow::mac {

inline constexpr char swipeMessage[] = "DSWP%1i%2i";

enum class SwipePhase : uint8_t
{
  Begin = 1,
  Change = 2,
  End = 4,
  Cancel = 8
};

struct Swipe
{
  SwipePhase phase;
  int16_t progress;
  static constexpr int scale = 10000;
  static constexpr double refreshSeconds = .9;
  static constexpr double timeoutSeconds = 5.;
};

// The two low bits of each axis select three and four fingers independently.
struct SwipeSettings
{
  static constexpr int three = 1;
  static constexpr int four = 2;
  int horizontal = four;
  int vertical = four;
  bool continuous = false;

  static int axis(int threeFinger, int fourFinger, bool drag)
  {
    if (threeFinger < 0 && fourFinger < 0)
      return four;
    // macOS uses 2 for the Spaces and Mission Control swipe assignments.
    return (!drag && threeFinger == 2 ? three : 0) | (fourFinger == 2 ? four : 0);
  }

  static SwipeSettings current(bool continuous = false)
  {
    const auto domain = CFSTR("com.apple.AppleMultitouchTrackpad");
    const auto value = [domain](CFStringRef key) {
      Boolean valid = false;
      const auto number = CFPreferencesGetAppIntegerValue(key, domain, &valid);
      return valid ? static_cast<int>(number) : -1;
    };
    const bool drag = CFPreferencesGetAppBooleanValue(CFSTR("TrackpadThreeFingerDrag"), domain, nullptr);
    return {
        axis(
            value(CFSTR("TrackpadThreeFingerHorizSwipeGesture")), value(CFSTR("TrackpadFourFingerHorizSwipeGesture")),
            drag
        ),
        axis(
            value(CFSTR("TrackpadThreeFingerVertSwipeGesture")), value(CFSTR("TrackpadFourFingerVertSwipeGesture")),
            drag
        ),
        continuous
    };
  }

  // Personal builds tag the obsolete 16-bit warp-zone field of DINF.
  static constexpr int tag = 0x53a0;
  int encode() const
  {
    return (continuous ? tag + 0x10 : tag) | horizontal | (vertical << 2);
  }
  static SwipeSettings decode(int value)
  {
    const bool continuous = (value & 0xfff0) == tag + 0x10;
    if (!continuous && (value & 0xfff0) != tag)
      return {};
    return {value & 3, (value >> 2) & 3, continuous};
  }

  bool operator==(const SwipeSettings &) const = default;

  static bool accepts(int axis, int fingers)
  {
    return (fingers == 3 && (axis & three)) || (fingers == 4 && (axis & four));
  }
};
} // namespace deskflow::mac
