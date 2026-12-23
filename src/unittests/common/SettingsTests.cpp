/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "SettingsTests.h"

#include <QFile>
#include <QSignalSpy>

void SettingsTests::initTestCase()
{
  QFile oldSettings(m_settingsFile);
  if (oldSettings.exists())
    oldSettings.remove();
}

void SettingsTests::setSettingsFile()
{
  Settings::setSettingsFile(m_settingsFile);
}

void SettingsTests::setStateFile()
{
  Settings::setStateFile(m_stateFile);
}

void SettingsTests::settingsFile()
{
  QVERIFY(Settings::settingsFile().endsWith(m_settingsFile));
}

void SettingsTests::settingsPath()
{
  QVERIFY(Settings::settingsPath().endsWith(m_settingsPath));
}

void SettingsTests::tlsDir()
{
  QVERIFY(Settings::tlsDir().endsWith(m_expectedTlsDir));
}

void SettingsTests::tlsTrustedServersDb()
{
  QVERIFY(Settings::tlsTrustedServersDb().endsWith(m_expectedTlsServerDB));
}

void SettingsTests::tlsTrustedClientsDb()
{
  QVERIFY(Settings::tlsTrustedClientsDb().endsWith(m_expectedTlsClientDB));
}

void SettingsTests::checkValidSettings()
{
  QSignalSpy spy(Settings::instance(), &Settings::settingsChanged);
  QVERIFY(spy.isValid());

  const auto keysToCheck = QRegularExpression(QLatin1String("[^%1]").arg(Settings::Core::ComputerName));
  const auto validKeys = Settings::validKeys().filter(keysToCheck);
  for (const auto &setting : validKeys) {
    const auto value = Settings::value(setting).toString();
    QCOMPARE(Settings::defaultValue(setting).toString(), value);

    Settings::setValue(setting, "NEW_VALUE");
    QCOMPARE(spy.count(), 1);
    QCOMPARE(qvariant_cast<QString>(spy.first().at(0)), setting);
    QCOMPARE(Settings::value(setting).toString(), "NEW_VALUE");

    Settings::setValue(setting);
    QCOMPARE(spy.count(), 2);
    QCOMPARE(Settings::value(setting).toString(), value);

    // Reset the spy for the next loop
    spy.clear();
    QCOMPARE(spy.count(), 0);
  }
}

void SettingsTests::checkCleanComputerName()
{
  const auto input = QStringLiteral("--!_ _-C@o#mpu$t%e^&*(r)= +Name\n[1]2|3?4--5>6<,7`~/8*90\\.lan--..    ..");
  const auto expected = QStringLiteral("Computer_Name_1234--567890.lan");

  Settings::setValue(Settings::Core::ComputerName, input);

  QCOMPARE(Settings::value(Settings::Core::ComputerName).toString(), expected);
}

void SettingsTests::checkCleanComputerName_LongName()
{
  QString input;
  input.fill('f', 300);
  input.prepend('.');

  QString expected;
  expected.fill('f', 255);

  Settings::setValue(Settings::Core::ComputerName, input);

  QCOMPARE(Settings::value(Settings::Core::ComputerName).toString(), expected);
}

void SettingsTests::checkClearState()
{
  Settings::setValue(Settings::Gui::WindowGeometry, QRect(1, 2, 3, 4));
  QVERIFY(Settings::value(Settings::Gui::WindowGeometry).toRect().isValid());

  Settings::clearState();

  QVERIFY(!Settings::value(Settings::Gui::WindowGeometry).toRect().isValid());
}

void SettingsTests::thunderboltPowerDefaults()
{
  for (const auto &key : {"mac/wakeOnCable", "mac/wakeOnPointer", "mac/preventIdleSleep", "mac/onlyOnAC"}) {
    QVERIFY2(Settings::validKeys().contains(key), key);
    QVERIFY(Settings::defaultValue(key).toBool());
    Settings::setValue(key, false);
    QVERIFY(!Settings::value(key).toBool());
    Settings::setValue(key);
  }
}

void SettingsTests::connectionMode()
{
  const auto key = QStringLiteral("mac/thunderboltAuto");
  QVERIFY(Settings::validKeys().contains(key));
  QCOMPARE(Settings::defaultValue(key).toBool(), QString(kInstanceId).endsWith("-personal"));
  Settings::setValue(key, false);
  QVERIFY(!Settings::value(key).toBool());
  Settings::setValue(key);
  Settings::setValue(Settings::Client::RemoteHost, "manual.local");
  Settings::setValue(Settings::Mac::WakeOnPointer, false);
  QVERIFY(Settings::wakeOnPointerEntry()); // Manual connections retain the original behavior.
  Settings::setValue(Settings::Core::PreventSleep, true);
  Settings::useThunderboltEndpoint(false, "fe80::2%bridge0", 24801);
  QCOMPARE(Settings::value(Settings::Client::RemoteHost).toString(), "fe80::2%bridge0");
  QCOMPARE(Settings::value(Settings::Core::Port).toInt(), 24801);
  QVERIFY(!Settings::value(Settings::Core::PreventSleep).toBool());
  QVERIFY(!Settings::wakeOnPointerEntry());
  Settings::setValue(Settings::Mac::WakeOnPointer, true);
  QVERIFY(Settings::wakeOnPointerEntry());
  QVERIFY(QSettings(m_settingsFile, QSettings::IniFormat).value(Settings::Core::PreventSleep).toBool());
  QVERIFY(Settings::value(Settings::Security::CheckPeers).toBool());
  QCOMPARE(
      QSettings(m_settingsFile, QSettings::IniFormat).value(Settings::Client::RemoteHost).toString(), "manual.local"
  );
  Settings::useThunderboltEndpoint(true, "fe80::3%bridge0", 24802);
  QCOMPARE(Settings::value(Settings::Core::Interface).toString(), "fe80::3%bridge0");
}

QTEST_MAIN(SettingsTests)
