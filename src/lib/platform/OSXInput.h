// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#pragma once

#include "OSXSwipeSettings.h"
#include "base/Event.h"
#include <CoreGraphics/CoreGraphics.h>
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace deskflow::mac {

inline std::optional<CGPoint> parkingPoint(CGRect display, CGRect dock, CGPoint pointer)
{
  if (!std::isfinite(dock.origin.x) || !std::isfinite(dock.origin.y) || !std::isfinite(dock.size.width) ||
      !std::isfinite(dock.size.height) || dock.size.width <= 0 || dock.size.height <= 0 ||
      !CGRectContainsPoint(display, pointer) || !CGRectContainsPoint(dock, pointer) || display.size.width <= 2)
    return {};

  const auto overlap = CGRectIntersection(display, dock);
  const bool right = overlap.size.height > overlap.size.width && CGRectGetMidX(overlap) > CGRectGetMidX(display);
  const CGPoint local{
      right ? 0 : display.size.width - 1, display.size.height - std::min(120., display.size.height / 2)
  };
  if (CGRectContainsPoint(dock, {display.origin.x + local.x, display.origin.y + local.y}))
    return {};
  return local;
}

enum class Action
{
  None,
  Next,
  Previous,
  Mission,
  Windows,
  Back,
  Forward,
  ZoomIn,
  ZoomOut,
  Language
};

struct Frame
{
  int fingers = 0;
  double x = 0;
  double y = 0;
  double span = 0;
  double time = 0;
};

struct SwipeEvent : EventData
{
  explicit SwipeEvent(Swipe value) : swipe(value)
  {
  }
  Swipe swipe;
};

class Gesture
{
public:
  std::optional<Swipe> takeSwipe()
  {
    return std::exchange(m_pending, std::nullopt);
  }

  Action update(Frame frame, SwipeSettings swipes = {})
  {
    m_pending.reset();
    if (m_tracking && (frame.time < m_lastContact || frame.time - m_lastContact >= Swipe::timeoutSeconds)) {
      // A late release belongs to the expired gesture. Start fresh at the next contact.
      *this = {};
      m_pending = Swipe{SwipePhase::Cancel, 0};
      return Action::None;
    }
    if (m_tracking && (frame.fingers != m_start.fingers || swipes != m_swipes)) {
      const double distance = std::abs(m_progress);
      const double age = frame.time - m_previous.time;
      const bool flick = age >= 0 && age <= .08 && distance >= .13 && m_fastOutward;
      const bool complete = frame.fingers < m_start.fingers && swipes == m_swipes && (distance >= .5 || flick);
      const int16_t destination = complete ? (m_progress < 0 ? -Swipe::scale : Swipe::scale) : 0;
      *this = {};
      m_done = frame.fingers != 0;
      m_pending = Swipe{complete ? SwipePhase::End : SwipePhase::Cancel, destination};
      return Action::None;
    }
    if (!frame.fingers) {
      *this = {};
      return Action::None;
    }
    if (!m_start.fingers)
      m_swipes = swipes;
    if (m_swipes != swipes)
      m_done = true;
    // A partial release must never start a second gesture.
    if (m_done || frame.fingers < m_start.fingers)
      return Action::None;
    if (frame.fingers != m_start.fingers) {
      m_start = frame;
      m_previous = frame;
      return Action::None;
    }
    const double dx = frame.x - m_start.x;
    const double dy = frame.y - m_start.y;
    const double span = frame.span - m_start.span;
    const double elapsed = frame.time - m_start.time;
    if (swipes.continuous && SwipeSettings::accepts(swipes.horizontal, frame.fingers) &&
        (m_tracking || (std::abs(dx) >= .023 && std::abs(dx) > 1.5 * std::abs(dy)))) {
      m_lastContact = frame.time;
      // Preserve the initial sensitivity: 22% of the pad moves half a Space.
      constexpr double fullTravel = .44;
      const double progress = std::clamp(dx / fullTravel, -1., 1.);
      // Discard travel beyond the edge so reversal takes effect immediately.
      if (std::abs(dx) > fullTravel)
        m_start.x = frame.x - progress * fullTravel;
      if (!m_tracking || std::abs(progress - m_progress) >= .001) {
        m_pending = Swipe{
            m_tracking ? SwipePhase::Change : SwipePhase::Begin,
            static_cast<int16_t>(std::round(progress * Swipe::scale))
        };
        const double interval = frame.time - m_previous.time;
        const double advance = std::abs(progress) - std::abs(m_progress);
        m_fastOutward = interval > 0 && advance >= .8 * interval && progress * m_progress >= 0;
        m_previous = frame;
        m_progress = progress;
        m_tracking = true;
        m_lastSent = frame.time;
      } else if (frame.time - m_lastSent >= Swipe::refreshSeconds) {
        // Only real contact frames keep a stationary swipe alive. Do not refresh flick velocity.
        m_pending = Swipe{SwipePhase::Change, static_cast<int16_t>(std::round(m_progress * Swipe::scale))};
        m_lastSent = frame.time;
      }
      return Action::None;
    }
    if ((frame.fingers == 3 || frame.fingers == 4) && elapsed < 1.2) {
      const auto previous = m_previous;
      m_previous = frame;
      if (!swipes.continuous && SwipeSettings::accepts(swipes.horizontal, frame.fingers) &&
          swiped(dx, dy, previous.x - m_start.x, elapsed, .092))
        return finish(dx < 0 ? Action::Next : Action::Previous);
      if (SwipeSettings::accepts(swipes.vertical, frame.fingers) &&
          swiped(dy, dx, previous.y - m_start.y, elapsed, .076))
        return finish(dy > 0 ? Action::Mission : Action::Windows);
    }
    if (frame.fingers == 2) {
      if (std::abs(span) > .078 && std::abs(span) > 1.45 * std::hypot(dx, dy))
        return finish(span > 0 ? Action::ZoomIn : Action::ZoomOut);
      if (std::abs(dx) > .21 && std::abs(dx) > 3 * std::abs(dy) && std::abs(span) < .06 && elapsed < .48)
        return finish(dx > 0 ? Action::Back : Action::Forward);
    }
    return Action::None;
  }

private:
  static bool swiped(double delta, double cross, double previous, double elapsed, double threshold)
  {
    const auto distance = std::abs(delta);
    if (distance > threshold && distance > 1.4 * std::abs(cross))
      return true;

    // Commit early only when consecutive samples show clear progress along one axis.
    return elapsed > 0 && elapsed <= .12 && distance > .6 * threshold && distance > 2 * std::abs(cross) &&
           previous * delta > 0 && std::abs(previous) >= .25 * threshold && distance > std::abs(previous);
  }

  Action finish(Action action)
  {
    m_done = true;
    return action;
  }

  std::optional<Swipe> m_pending;
  double m_lastContact = 0;
  double m_lastSent = 0;
  double m_progress = 0;
  bool m_tracking = false;
  bool m_fastOutward = false;
  SwipeSettings m_swipes;
  Frame m_start;
  Frame m_previous;
  bool m_done = false;
};

class RemoteInput
{
public:
  static void parkCursor();
  static void start();
  static void stop();
  static bool suppressScroll();
  static void setSwipes(SwipeSettings settings);
  static void setTarget(class OSXInputTarget *target);
};

class OSXInputTarget
{
public:
  virtual void sendSwipe(Swipe swipe) = 0;
  virtual void sendShortcut(Action action) = 0;
  virtual ~OSXInputTarget() = default;
};
} // namespace deskflow::mac
