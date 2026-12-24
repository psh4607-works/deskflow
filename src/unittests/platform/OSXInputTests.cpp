// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "platform/OSXCursorDiagnostics.h"
#include "platform/OSXInput.h"
#include "platform/OSXSwipePlayer.h"

#include <QTemporaryDir>
#include <QTest>

using namespace deskflow::mac;

class OSXInputTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void reportLocalMotionOncePerRemoteVisit()
  {
    CursorMotion motion;
    QVERIFY(!motion.changed({150, 30}));
    motion.begin({150, 30});
    QVERIFY(!motion.changed({150, 30}));
    QVERIFY(motion.changed({151, 30}));
    QVERIFY(!motion.changed({152, 31}));
    motion.begin({152, 31});
    QVERIFY(motion.changed({152, 32}));
    motion.begin({152, 32});
    motion.end();
    QVERIFY(!motion.changed({152, 33}));
  }

  void cursorLogRetention()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile unrelated(dir.filePath("cursor-2020-01-01-extra.log"));
    QVERIFY(unrelated.open(QIODevice::WriteOnly));
    unrelated.close();
    CursorLog log(dir.path());
    const auto now = QDateTime::fromString("2026-12-22T12:00:00.123Z", Qt::ISODateWithMs);
    QVERIFY(log.append(now.addDays(-14), "enter"));
    QVERIFY(log.append(now.addDays(-13), "leave"));
    QVERIFY(log.append(now, "tap-disabled"));
    QVERIFY(log.append(now, "tap-enabled"));
    QVERIFY(!QFile::exists(dir.filePath("cursor-2026-12-08.log")));
    QVERIFY(unrelated.exists());
    QVERIFY(QFile::exists(dir.filePath("cursor-2026-12-09.log")));
    QFile file(dir.filePath("cursor-2026-12-22.log"));
    QVERIFY(file.open(QIODevice::ReadWrite));
    QCOMPARE(
        file.readAll(), QByteArray("2026-12-22T12:00:00.123Z tap-disabled\n2026-12-22T12:00:00.123Z tap-enabled\n")
    );
    QVERIFY(file.resize(7000000));
    QVERIFY(!log.append(now, "overflow"));
    QCOMPARE(file.size(), 7000000);
  }

  void flushCursorLogOnShutdown()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("logs");
    {
      CursorDiagnostics diagnostics(true, path, [] { return CGPointZero; });
      diagnostics.record("detach", 17);
      diagnostics.record("enter");
    }
    const auto files = QDir(path).entryList({"cursor-*.log"}, QDir::Files, QDir::Name);
    QVERIFY(!files.empty());
    QByteArray lines;
    for (const auto &name : files) {
      QFile file(QDir(path).filePath(name));
      QVERIFY(file.open(QIODevice::ReadOnly));
      lines += file.readAll();
    }
    QVERIFY(lines.contains(" server detach result=17\n"));
    QVERIFY(lines.endsWith(" server enter\n"));
  }

  void ignoreReturnWarpAfterRemoteMotion()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    CGPoint point{100, 42};
    {
      CursorDiagnostics diagnostics(true, dir.path(), [&point] { return point; });
      diagnostics.record("first-visit");
      diagnostics.beginRemote();
      diagnostics.endRemote();
      point.x += 10;
      diagnostics.onMotion();
      diagnostics.endRemote();
      diagnostics.beginRemote();
      diagnostics.record("second-visit");
      point.y += 10;
      diagnostics.onMotion();
      diagnostics.endRemote();
      diagnostics.record("enter");
    }
    QByteArray lines;
    for (const auto &name : QDir(dir.path()).entryList({"cursor-*.log"})) {
      QFile file(dir.filePath(name));
      QVERIFY(file.open(QIODevice::ReadOnly));
      lines += file.readAll();
    }
    QCOMPARE(lines.count("local-pointer-moved"), 1);
    QVERIFY(lines.indexOf("local-pointer-moved") > lines.indexOf("second-visit"));
  }

  void dockOnExternalScreen()
  {
    const CGRect screen = CGRectMake(-300, -900, 1440, 900);
    const CGRect bottom = CGRectMake(0, -80, 700, 80);
    QVERIFY(!parkingPoint(screen, bottom, {-10, -15}));
    QVERIFY(!parkingPoint(screen, CGRectNull, {10, -15}));
    QVERIFY(!parkingPoint(screen, screen, {10, -15}));
    const auto point = parkingPoint(screen, bottom, {10, -15});
    QVERIFY(point);
    QCOMPARE(point->x, 1439.);
    QCOMPARE(point->y, 780.);
    const auto right = parkingPoint(screen, CGRectMake(1040, -800, 100, 700), {1100, -500});
    QVERIFY(right);
    QCOMPARE(right->x, 0.);
    const auto left = parkingPoint(screen, CGRectMake(-300, -800, 100, 700), {-280, -500});
    QVERIFY(left);
    QCOMPARE(left->x, 1439.);
  }

  void continuousHorizontalSwipe()
  {
    Gesture gesture;
    const auto settings = SwipeSettings::decode(0x53ba);
    gesture.update({4, .5, .5, 0, 0}, settings);
    QCOMPARE(gesture.update({4, .38, .5, 0, .3}, settings), Action::None);
    auto swipe = gesture.takeSwipe();
    QVERIFY(swipe);
    QCOMPARE(swipe->phase, SwipePhase::Begin);
    QCOMPARE(swipe->progress, -2727);
    gesture.update({4, .38, .5, 0, 2}, settings);
    const auto held = gesture.takeSwipe();
    QVERIFY(held);
    QCOMPARE(held->progress, swipe->progress);
    QCOMPARE(held->phase, SwipePhase::Change);
    gesture.update({4, .445, .5, 0, 3}, settings);
    swipe = gesture.takeSwipe();
    QVERIFY(swipe);
    QCOMPARE(swipe->phase, SwipePhase::Change);
    QCOMPARE(swipe->progress, -1250);
    gesture.update({3, .1, .5, 0, 3.1}, settings);
    swipe = gesture.takeSwipe();
    QVERIFY(swipe);
    QCOMPARE(swipe->phase, SwipePhase::Cancel);
    gesture.update({}, settings);
    QVERIFY(!gesture.takeSwipe());
  }

  void fullWidthSwipeAndReverse()
  {
    const SwipeSettings settings{SwipeSettings::four, SwipeSettings::four, true};
    for (const int direction : {-1, 1}) {
      Gesture gesture;
      gesture.update({4, .5, .5}, settings);
      double time = 0;
      for (int step : {2, 3, 4, 3, 2, 1, 0}) {
        time += .3;
        gesture.update({4, .5 + direction * step * .11, .5, 0, time}, settings);
        const auto swipe = gesture.takeSwipe();
        QVERIFY(swipe);
        QCOMPARE(swipe->progress, direction * step * 2500);
        time += .7;
        gesture.update({4, .5 + direction * step * .11, .5, 0, time}, settings);
        QVERIFY(!gesture.takeSwipe());
      }
      gesture.update({0, 0, 0, 0, time + .1}, settings);
      const auto release = gesture.takeSwipe();
      QVERIFY(release);
      QCOMPARE(release->phase, SwipePhase::Cancel);
    }
  }

  void reverseFromEdge()
  {
    Gesture gesture;
    const SwipeSettings settings{SwipeSettings::four, SwipeSettings::four, true};
    gesture.update({4, .2, .5}, settings);
    gesture.update({4, .8, .5, 0, 1}, settings);
    const auto edge = gesture.takeSwipe();
    QVERIFY(edge);
    QCOMPARE(edge->progress, Swipe::scale);
    gesture.update({4, .789, .5, 0, 1.1}, settings);
    const auto reverse = gesture.takeSwipe();
    QVERIFY(reverse);
    QCOMPARE(reverse->progress, 9750);
  }

  void liveContactRefreshesSwipe()
  {
    Gesture gesture;
    const SwipeSettings settings{SwipeSettings::four, SwipeSettings::four, true};
    gesture.update({4, .5, .5}, settings);
    gesture.update({4, .4, .5, 0, .1}, settings);
    const auto start = gesture.takeSwipe();
    QVERIFY(start);
    for (int second = 1; second <= 12; ++second) {
      gesture.update({4, .4, .5, 0, second + .1}, settings);
      const auto refresh = gesture.takeSwipe();
      QVERIFY(refresh);
      QCOMPARE(refresh->phase, SwipePhase::Change);
      QCOMPARE(refresh->progress, start->progress);
    }
    gesture.update({0, 0, 0, 0, 12.11}, settings);
    const auto release = gesture.takeSwipe();
    QVERIFY(release);
    QCOMPARE(release->phase, SwipePhase::Cancel);
  }

  void missingReleaseDoesNotCompleteOnLateFrame()
  {
    Gesture gesture;
    const SwipeSettings settings{SwipeSettings::four, SwipeSettings::four, true};
    gesture.update({4, .5, .5}, settings);
    gesture.update({4, .2, .5, 0, .1}, settings);
    gesture.update({0, 0, 0, 0, 8}, settings);
    const auto release = gesture.takeSwipe();
    QVERIFY(release);
    QCOMPARE(release->phase, SwipePhase::Cancel);
  }

  void swipeReleaseSpeed()
  {
    const SwipeSettings settings{SwipeSettings::four, SwipeSettings::four, true};
    for (bool hold : {true, false}) {
      Gesture gesture;
      gesture.update({4, .5, .5}, settings);
      gesture.update({4, .46, .5, 0, 1}, settings);
      gesture.update({4, .42, .5, 0, 1.05}, settings);
      gesture.update({0, 0, 0, 0, hold ? 2. : 1.06}, settings);
      const auto release = gesture.takeSwipe();
      QVERIFY(release);
      QCOMPARE(release->phase, hold ? SwipePhase::Cancel : SwipePhase::End);
    }
  }

  void slowReleaseAndInterruption()
  {
    const SwipeSettings settings{SwipeSettings::three, SwipeSettings::four, true};
    for (const int direction : {-1, 1}) {
      Gesture gesture;
      gesture.update({3, .5, .5}, settings);
      gesture.update({3, .5 + direction * .04, .5, 0, 2}, settings);
      QVERIFY(gesture.takeSwipe());
      auto interrupted = gesture;
      interrupted.update({3, .7, .5}, {});
      auto cancel = interrupted.takeSwipe();
      QVERIFY(cancel);
      QCOMPARE(cancel->phase, SwipePhase::Cancel);
      gesture.update({3, .5 + direction * .24, .5, 0, 4}, settings);
      gesture.update({0, 0, 0, 0, 5}, settings);
      const auto end = gesture.takeSwipe();
      QVERIFY(end);
      QCOMPARE(end->phase, SwipePhase::End);
      QCOMPARE(end->progress, direction * Swipe::scale);
    }
    Gesture vertical;
    vertical.update({4, .5, .5}, settings);
    QCOMPARE(vertical.update({4, .51, .65, 0, .2}, settings), Action::Mission);
    QVERIFY(!vertical.takeSwipe());
  }

  void dockGestureSerialization()
  {
    if (__builtin_available(macOS 27.0, *)) {
      for (auto phase : {SwipePhase::Begin, SwipePhase::Change, SwipePhase::Cancel, SwipePhase::End}) {
        const double progress = phase == SwipePhase::Change ? -2. : phase == SwipePhase::End ? -1 : 0;
        auto event = SwipePlayer::createEvent(phase, progress);
        QVERIFY(event);
        QCOMPARE(static_cast<int>(CGEventGetType(event)), 30);
        QCOMPARE(CGEventGetIntegerValueField(event, static_cast<CGEventField>(132)), static_cast<int>(phase));
        QCOMPARE(CGEventGetDoubleValueField(event, static_cast<CGEventField>(124)), progress);
        CFRelease(event);
      }
    }
  }

  void swipePreferences()
  {
    QCOMPARE(SwipeSettings::axis(2, 2, true), SwipeSettings::four);
    QCOMPARE(SwipeSettings::axis(2, 0, true), 0);
    QCOMPARE(SwipeSettings::axis(2, 0, false), SwipeSettings::three);
    QCOMPARE(SwipeSettings::axis(0, 0, false), 0);
    QCOMPARE(SwipeSettings::axis(-1, -1, false), SwipeSettings::four);
    QCOMPARE(SwipeSettings::axis(1, 0, false), 0);
  }

  void changingClientsRequiresFreshContact()
  {
    Gesture gesture;
    const SwipeSettings three{SwipeSettings::three, SwipeSettings::three};
    gesture.update({3, .5, .3});
    QCOMPARE(gesture.update({3, .3, .3, 0, .1}, three), Action::None);
    gesture.update({});
    gesture.update({3, .5, .3}, three);
    QCOMPARE(gesture.update({3, .3, .3, 0, .1}, three), Action::Next);
  }

  void remoteSwipeDirections()
  {
    Gesture gesture;
    auto update = [&](Frame frame) { return gesture.update(frame, {SwipeSettings::three, SwipeSettings::four}); };
    update({3, .5, .3});
    QCOMPARE(update({3, .3, .3, 0, .15}), Action::Next);
    QCOMPARE(update({4, .7, .3, 0, .18}), Action::None);
    update({});
    update({3, .5, .3});
    QCOMPARE(update({3, .5, .5, 0, .15}), Action::None);
    update({});
    update({4, .5, .3});
    QCOMPARE(update({4, .5, .5, 0, .15}), Action::Mission);
    update({});
    update({4, .5, .3});
    QCOMPARE(update({4, .3, .3, 0, .15}), Action::None);
  }

  void fastSwipeRecognition()
  {
    for (const auto action : {Action::Next, Action::Previous, Action::Mission, Action::Windows}) {
      const bool horizontal = action == Action::Next || action == Action::Previous;
      const double direction = action == Action::Next || action == Action::Windows ? -1. : 1.;
      Gesture gesture;
      int first = -1;
      for (int i = 0; i <= 24; ++i) {
        const double time = i / 120.;
        const double distance = direction * time;
        const auto result =
            gesture.update({4, .5 + (horizontal ? distance : 0), .3 + (horizontal ? 0 : distance * .65), 0, time});
        if (result != Action::None) {
          QCOMPARE(result, action);
          QCOMPARE(first, -1);
          first = i;
        }
      }
      QVERIFY(first > 0);
      QVERIFY2(first <= (horizontal ? 8 : 9), qPrintable(QString("first frame: %1").arg(first)));
    }
  }

  void ignoreUncertainSwipes()
  {
    for (int count : {3, 4}) {
      Gesture gesture;
      gesture.update({count, .5, .3});
      QCOMPARE(gesture.update({count, .52, .31, 0, .02}), Action::None);
      QCOMPARE(gesture.update({count, .57, .36, 0, .06}), Action::None);
      QCOMPARE(gesture.update({count, .57, .3, 0, .4}), Action::None);
      if (count == 3)
        QCOMPARE(gesture.update({count, .75, .3, 0, .5}), Action::None);
      else
        QCOMPARE(gesture.update({count, .61, .3, 0, .5}), Action::Previous);
    }
  }

  void oneActionPerContactSequence()
  {
    Gesture gesture;
    QCOMPARE(gesture.update({4, .5, .5}), Action::None);
    QCOMPARE(gesture.update({4, .3, .5}), Action::Next);
    QCOMPARE(gesture.update({4, .1, .5}), Action::None);
    QCOMPARE(gesture.update({2, .1, .5}), Action::None);
    QCOMPARE(gesture.update({2, .5, .5}), Action::None);
    gesture.update({});
    gesture.update({4, .3, .5});
    QCOMPARE(gesture.update({4, .5, .5}), Action::Previous);
  }

  void twoFingerScrollAndPinch()
  {
    Gesture gesture;
    gesture.update({2, .3, .5});
    QCOMPARE(gesture.update({2, .6, .5, 0, .6}), Action::None);
    gesture.update({});
    gesture.update({2, .3, .5});
    QCOMPARE(gesture.update({2, .6, .5, 0, .3}), Action::Back);
    gesture.update({});
    gesture.update({2, .3, .5, .2});
    QCOMPARE(gesture.update({2, .3, .5, .3}), Action::ZoomIn);
    QCOMPARE(gesture.update({2, .3, .5, .1}), Action::None);
  }
};

QTEST_APPLESS_MAIN(OSXInputTests)
#include "OSXInputTests.moc"
