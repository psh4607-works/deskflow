// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "platform/OSXInput.h"

#include <QTest>

using namespace deskflow::mac;

class OSXInputTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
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
