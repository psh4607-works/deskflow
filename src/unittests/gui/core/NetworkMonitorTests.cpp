/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "NetworkMonitorTests.h"

#include "gui/core/NetworkMonitor.h"

#include "common/Settings.h"
#include "gui/core/CoreProcess.h"
#include "gui/widgets/StatusBar.h"
#ifdef Q_OS_MACOS
#include "gui/dialogs/ThunderboltPowerDialog.h"
#include <QCheckBox>
#include <QSocketNotifier>
#endif
#include <QLabel>
#include <QSignalSpy>
#include <QTemporaryDir>

using namespace deskflow::gui;
void NetworkMonitorTests::testVirtualInterface()
{
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("vboxnet0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("vboXnet0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("vmnet0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("docker-bridge")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("virbr0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("veth0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("br-0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("tun0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("utun0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("awdl0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("p2p0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("llw0")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("anpi5")));
  QVERIFY(NetworkMonitor::isVirtualInterface(QStringLiteral("tap1")));

  QVERIFY(!NetworkMonitor::isVirtualInterface(QStringLiteral("eth0")));
  QVERIFY(!NetworkMonitor::isVirtualInterface(QStringLiteral("enp0s0f")));
  QVERIFY(!NetworkMonitor::isVirtualInterface(QStringLiteral("wifi")));
  QVERIFY(!NetworkMonitor::isVirtualInterface(QStringLiteral("wlan0")));
}
#ifdef Q_OS_MACOS
void NetworkMonitorTests::testScopedAddress()
{
  const auto interfaces = QNetworkInterface::allInterfaces();
  QVERIFY(!NetworkMonitor::linkAvailable(QHostAddress::LocalHost, {}));
  QVERIFY(NetworkMonitor::linkAvailable(QHostAddress::LocalHost, interfaces));
  QHostAddress address(QHostAddress::LocalHostIPv6);
  address.setScopeId(QStringLiteral("nonexistent-test-interface"));
  QVERIFY(!NetworkMonitor::linkAvailable(address, interfaces));
}
#endif

#ifdef Q_OS_MACOS
void NetworkMonitorTests::automaticDiscovery()
{
  if (!Settings::personalBuild())
    QSKIP("Personal macOS build only");
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("test.conf"));
  Settings::setStateFile(dir.filePath("test.state"));
  Settings::setValue(Settings::Client::RemoteHost, "manual.local");
  StatusBar status;
  status.setStatus(deskflow::core::ConnectionState::Connected, deskflow::core::ProcessState::Started, false);
  for (const auto *label : status.findChildren<QLabel *>())
    QVERIFY(!label->text().contains("manual.local"));
  for (const auto *label : status.findChildren<QLabel *>())
    QVERIFY(!label->text().contains("via Thunderbolt"));
  Settings::setValue(Settings::Security::TlsEnabled, false);
  ServerConfig config;
  CoreProcess core(config);
  core.setMode(Settings::CoreMode::Client);
  core.start();
  QCOMPARE(core.processState(), deskflow::core::ProcessState::RetryPending);
  QVERIFY(core.link().status().contains("TLS"));
  QVERIFY(core.link().endpoint().address.isEmpty());
  QVERIFY(core.requested());
  QCOMPARE(Settings::value(Settings::Client::RemoteHost).toString(), "manual.local");
  core.stop();
  QCOMPARE(core.processState(), deskflow::core::ProcessState::Stopped);
  QVERIFY(!core.requested());
  Settings::setValue(Settings::Security::TlsEnabled, true);
  Settings::setValue(Settings::Security::CheckPeers, false);
  core.setMode(Settings::CoreMode::Server);
  core.start();
  QVERIFY(core.link().status().contains("TLS"));
  core.stop();
}

void NetworkMonitorTests::routeRecovery()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("route.conf"));
  Settings::setStateFile(dir.filePath("route.state"));
  Settings::setValue(Settings::Mac::ThunderboltAuto, true);
  Settings::setValue(Settings::Mac::WakeOnCable, false);
  Settings::setValue(Settings::Mac::PreventIdleSleep, false);
  Settings::setValue(Settings::Security::TlsEnabled, true);
  Settings::setValue(Settings::Security::CheckPeers, true);
  // An invalid port exercises server discovery without advertising a test service.
  Settings::setValue(Settings::Core::Port, 65536);
  class TestLink : public ThunderboltLink
  {
  public:
    deskflow::DirectCable directCable() const override
    {
      return {};
    }
    bool reachable = false;
    using ThunderboltLink::refresh;
    bool hasRoute(int, const QString &) const override
    {
      return reachable;
    }
  };
  for (bool server : {true, false}) {
    TestLink link;
    link.start(server);
    if (link.status().contains("Waiting for Thunderbolt cable"))
      QSKIP("Requires an active Thunderbolt bridge");
    QVERIFY2(link.status().contains("route"), qPrintable(link.status()));
    QVERIFY(link.endpoint().address.isEmpty());
    link.reachable = true;
    link.refresh();
    QVERIFY(link.status().contains(server ? "Invalid server port" : "Looking for"));
    QSignalSpy changes(&link, &ThunderboltLink::statusChanged);
    link.refresh();
    QCOMPARE(changes.count(), 0);
    link.reachable = false;
    link.refresh();
    QVERIFY(link.status().contains("route"));
    link.stop();
    link.reachable = true;
    link.refresh();
    QVERIFY(link.status().isEmpty());
  }
}

void NetworkMonitorTests::directFallback()
{
  if (!qEnvironmentVariableIsSet("DESKFLOW_TEST_DIRECT"))
    QSKIP("Requires an active USB NCM cable");
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("direct.conf"));
  Settings::setStateFile(dir.filePath("direct.state"));
  Settings::setValue(Settings::Mac::ThunderboltAuto, true);
  Settings::setValue(Settings::Mac::WakeOnCable, false);
  Settings::setValue(Settings::Mac::PreventIdleSleep, false);
  Settings::setValue(Settings::Security::TlsEnabled, true);
  Settings::setValue(Settings::Security::CheckPeers, true);
  Settings::setValue(Settings::Core::Port, 24983);
  class TestLink : public ThunderboltLink
  {
  public:
    using ThunderboltLink::refresh;
    bool reachable = false;
    bool hasRoute(int, const QString &) const override
    {
      return reachable;
    }
  };
  TestLink link;
  link.start(true);
  QTRY_VERIFY_WITH_TIMEOUT(link.endpoint().address.startsWith("169.254."), 5000);
  const auto ipv4 = link.endpoint().address;
  link.reachable = true;
  link.refresh();
  QTRY_VERIFY_WITH_TIMEOUT(link.endpoint().address.endsWith("%bridge0"), 5000);
  QCOMPARE(link.endpoint().directAddress, ipv4);
  QVERIFY(link.endpoint().directIndex > 0);
  link.reachable = false;
  link.refresh();
  QTRY_COMPARE_WITH_TIMEOUT(link.endpoint().address, ipv4, 5000);
  link.stop();
  QVERIFY(link.endpoint().address.isEmpty());
}

void NetworkMonitorTests::routeSubscription()
{
  if (!Settings::personalBuild())
    QSKIP("Personal macOS build only");
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("monitor.conf"));
  Settings::setStateFile(dir.filePath("monitor.state"));
  Settings::setValue(Settings::Mac::ThunderboltAuto, true);
  NetworkMonitor monitor;
  bool subscribedAtFirstCheck = false;
  connect(&monitor, &NetworkMonitor::networkChanged, this, [&] {
    subscribedAtFirstCheck = monitor.findChild<QSocketNotifier *>() != nullptr;
  });
  monitor.startMonitoring();
  QVERIFY(subscribedAtFirstCheck);
  auto *watch = monitor.findChild<QSocketNotifier *>();
  QVERIFY(watch && watch->isEnabled());
  monitor.stopMonitoring();
  QVERIFY(!monitor.findChild<QSocketNotifier *>());
}

void NetworkMonitorTests::scopedDiscovery()
{
  QCOMPARE(ThunderboltLink::scopedAddress(QHostAddress("fe80::2")), "fe80::2%bridge0");
  QCOMPARE(ThunderboltLink::scopedAddress(QHostAddress("fe80::2%bridge0")), "fe80::2%bridge0");
  for (auto ip : {"fe80::2%en0", "fe80::2%bridge1", "::1", "ff02::1", "169.254.0.1", "192.168.1.1", "2001:db8::1"})
    QVERIFY(ThunderboltLink::scopedAddress(QHostAddress(ip)).isEmpty());
}

void NetworkMonitorTests::bridgeIntegration()
{
  const auto role = qEnvironmentVariable("DESKFLOW_TEST_BRIDGE");
  if (role != "server" && role != "client")
    QSKIP("Requires an isolated Thunderbolt test peer");
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("test.conf"));
  Settings::setStateFile(dir.filePath("test.state"));
  Settings::setValue(Settings::Core::ComputerName, "BridgeTest");
  Settings::setValue(Settings::Core::Port, 24983);
  Settings::setValue(Settings::Mac::ThunderboltAuto, true);
  Settings::setValue(Settings::Mac::WakeOnCable, false);
  ThunderboltLink link;
  connect(&link, &ThunderboltLink::statusChanged, this, [&] { qInfo() << link.status(); });
  link.start(role == "server");
  QTRY_COMPARE_WITH_TIMEOUT(link.endpoint().port, 24983, 9000);
  QVERIFY(link.endpoint().address.endsWith("%bridge0"));
  if (role == "client") {
    QCOMPARE(link.peer(), "BridgeTest");
    const auto oldAddress = link.endpoint().address;
    QTRY_VERIFY_WITH_TIMEOUT(link.endpoint().address.isEmpty(), 12000);
    QTRY_COMPARE_WITH_TIMEOUT(link.endpoint().port, 24984, 12000);
    QVERIFY(link.endpoint().address != oldAddress);
    QCOMPARE(link.endpoint().address, "fe80::1234%bridge0");
  } else {
    QTest::qWait(5000);
  }
  link.stop();
  QVERIFY(!link.active());
  QVERIFY(link.endpoint().address.isEmpty());
}

void NetworkMonitorTests::powerDialog()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("power.conf"));
  Settings::setStateFile(dir.filePath("power.state"));
  using Mac = Settings::Mac;
  using Power = ThunderboltPower;
  QVERIFY(!Power::shouldPreventSleep(false, true, false, true));
  QVERIFY(!Power::shouldPreventSleep(true, false, false, true));
  QVERIFY(!Power::shouldPreventSleep(true, true, true, false));
  QVERIFY(Power::shouldPreventSleep(true, true, true, true));
  QVERIFY(Power::shouldPreventSleep(true, true, false, false));

  ThunderboltPowerDialog client(nullptr, true);
  auto *prevent = client.findChild<QCheckBox *>(Mac::PreventIdleSleep);
  auto *adapter = client.findChild<QCheckBox *>(Mac::OnlyOnAC);
  auto *pointer = client.findChild<QCheckBox *>(Mac::WakeOnPointer);
  auto *cable = client.findChild<QCheckBox *>(Mac::WakeOnCable);
  QVERIFY(prevent && adapter && pointer && cable);
  QVERIFY(prevent->isChecked() && adapter->isChecked() && pointer->isChecked() && cable->isChecked());
  prevent->click();
  QVERIFY(!adapter->isEnabled() && adapter->isChecked());
  prevent->click();
  QVERIFY(adapter->isEnabled());
  adapter->click();
  prevent->click();
  pointer->click();
  cable->click();
  client.accept();
  ThunderboltPowerDialog server(nullptr, false);
  QVERIFY(!server.findChild<QCheckBox *>(Mac::WakeOnPointer)->isEnabled());
  QVERIFY(!server.findChild<QCheckBox *>(Mac::OnlyOnAC)->isChecked());
  QVERIFY(!server.findChild<QCheckBox *>(Mac::OnlyOnAC)->isEnabled());
  QVERIFY(!Settings::value(Mac::WakeOnPointer).toBool());
  server.findChild<QCheckBox *>(Mac::WakeOnCable)->click();
  server.reject();
  QVERIFY(!Settings::value(Mac::WakeOnCable).toBool());
}

void NetworkMonitorTests::idleSleepOnBridge()
{
  if (!Settings::personalBuild() ||
      !QNetworkInterface::interfaceFromName("bridge0").flags().testFlag(QNetworkInterface::IsRunning))
    QSKIP("Requires an active Thunderbolt bridge on a personal build");
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  Settings::setSettingsFile(dir.filePath("power.conf"));
  Settings::setStateFile(dir.filePath("power.state"));
  Settings::setValue(Settings::Mac::WakeOnCable, false);
  Settings::setValue(Settings::Mac::OnlyOnAC, false);
  Settings::setValue(Settings::Mac::PreventIdleSleep, true);
  const auto held = [] {
    QProcess pmset;
    pmset.start("/usr/bin/pmset", {"-g", "assertions"});
    if (!pmset.waitForFinished(3000))
      return false;
    for (const auto &line : pmset.readAllStandardOutput().split('\n')) {
      if (line.contains("pid " + QByteArray::number(QCoreApplication::applicationPid()) + "(") &&
          line.contains("PreventUserIdleSystemSleep") && line.contains("Deskflow Thunderbolt"))
        return true;
    }
    return false;
  };
  ThunderboltLink link;
  QVERIFY(!held());
  link.start(false);
  QTRY_VERIFY_WITH_TIMEOUT(held(), 1000);
  Settings::setValue(Settings::Mac::PreventIdleSleep, false);
  QTRY_VERIFY_WITH_TIMEOUT(!held(), 1000);
  Settings::setValue(Settings::Mac::PreventIdleSleep, true);
  QTRY_VERIFY_WITH_TIMEOUT(held(), 1000);
  link.stop();
  QTRY_VERIFY_WITH_TIMEOUT(!held(), 1000);
}
#endif

QTEST_MAIN(NetworkMonitorTests)
