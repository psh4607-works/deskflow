// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once

#include "OSXSwipePlayer.h"
#include "base/IEventQueue.h"
#include <chrono>
#include <functional>
#include <utility>

namespace deskflow::mac {

// One client connection owns one gesture. All transitions run on the event queue.
class SwipeSession
{
public:
  using Clock = std::chrono::steady_clock;
  using Post = std::function<bool(SwipePhase, double)>;
  using Record = std::function<void(const char *)>;
  using Now = std::function<Clock::time_point()>;

  SwipeSession(IEventQueue &events, Record record, Post post = SwipePlayer::post, Now now = Clock::now)
      : m_events(events),
        m_record(std::move(record)),
        m_post(std::move(post)),
        m_now(std::move(now))
  {
  }
  SwipeSession(const SwipeSession &) = delete;
  SwipeSession &operator=(const SwipeSession &) = delete;

  ~SwipeSession()
  {
    cancel("swipe-disconnect");
  }

  void play(Swipe swipe)
  {
    using enum SwipePhase;
    if (swipe.progress < -Swipe::scale || swipe.progress > Swipe::scale) {
      cancel("swipe-invalid");
      return;
    }
    const auto now = m_now();
    if (m_timer && remaining(now) <= 0)
      cancel("swipe-timeout");
    if (swipe.phase == Begin) {
      cancel("swipe-replaced");
      if (!m_post(Begin, 0)) {
        m_record("swipe-begin-failed");
        return;
      }
      m_record("swipe-begin");
      arm(Swipe::timeoutSeconds);
    }
    if (!m_timer)
      return;

    if (swipe.phase == Begin || swipe.phase == Change) {
      m_lastContact = now;
      // A stationary contact refreshes the deadline without replaying a Dock event.
      if (swipe.phase == Change && m_progress == swipe.progress)
        return;
      m_progress = swipe.progress;
      // Dock measures displacement in half-Spaces. End uses a signed direction.
      if (!m_post(Change, 2. * m_progress / Swipe::scale))
        cancel("swipe-change-failed");
    } else if (swipe.phase == End && (swipe.progress == Swipe::scale || swipe.progress == -Swipe::scale)) {
      if (m_post(End, swipe.progress > 0 ? 1 : -1)) {
        disarm();
        m_record("swipe-end");
      } else {
        cancel("swipe-end-failed");
      }
    } else {
      cancel(swipe.phase == Cancel ? "swipe-cancel" : "swipe-invalid");
    }
  }

  void cancel(const char *reason)
  {
    if (!m_timer)
      return;
    disarm();
    m_record(m_post(SwipePhase::Cancel, 0) ? reason : "swipe-cancel-failed");
  }

private:
  double remaining(Clock::time_point now) const
  {
    return Swipe::timeoutSeconds - std::chrono::duration<double>(now - m_lastContact).count();
  }

  void arm(double seconds)
  {
    m_timer = m_events.newOneShotTimer(seconds, nullptr);
    m_events.addHandler(EventTypes::Timer, m_timer, [this](const Event &) {
      const double left = remaining(m_now());
      if (left <= 0) {
        cancel("swipe-timeout");
      } else {
        disarm();
        arm(left);
      }
    });
  }

  void disarm()
  {
    m_events.removeHandler(EventTypes::Timer, m_timer);
    m_events.deleteTimer(m_timer);
    m_timer = nullptr;
  }

  IEventQueue &m_events;
  Record m_record;
  Post m_post;
  Now m_now;
  EventQueueTimer *m_timer = nullptr;
  Clock::time_point m_lastContact{};
  int16_t m_progress = 0;
};
} // namespace deskflow::mac
