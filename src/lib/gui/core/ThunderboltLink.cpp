// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "ThunderboltLink.h"
#include "common/Settings.h"

#include <QSocketNotifier>
#include <QUuid>
#include <QtEndian>
#include <SystemConfiguration/SystemConfiguration.h>
#include <dns_sd.h>
#include <functional>

namespace deskflow::gui {
namespace {
constexpr auto serviceType = "_deskflow-tb._tcp";
constexpr auto bridge = "bridge0";

// The notifier and its DNS-SD reference must be retired together, on the GUI thread.
class Operation : public QObject
{
public:
  DNSServiceRef ref = nullptr;
  ~Operation() override
  {
    delete m_notifier;
    if (ref)
      DNSServiceRefDeallocate(ref);
  }

  void watch(DNSServiceErrorType error, const std::function<void(int)> &fail)
  {
    if (error) {
      fail(error);
      return;
    }
    m_notifier = new QSocketNotifier(DNSServiceRefSockFD(ref), QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, [this, fail] {
      if (const auto result = DNSServiceProcessResult(ref)) {
        m_notifier->setEnabled(false);
        fail(result);
      }
    });
  }

private:
  QSocketNotifier *m_notifier = nullptr;
};
} // namespace

QString ThunderboltLink::scopedAddress(QHostAddress address)
{
  if (address.protocol() != QAbstractSocket::IPv6Protocol || !address.isLinkLocal() ||
      (!address.scopeId().isEmpty() && address.scopeId() != bridge))
    return {};
  address.setScopeId(bridge);
  return address.toString();
}

class ThunderboltLink::Discovery : public QObject
{
public:
  Discovery(ThunderboltLink &owner, int index, const QString &local)
      : link(owner),
        interfaceIndex(index),
        address(local)
  {
    if (link.m_server) {
      const auto port = Settings::value(Settings::Core::Port).toUInt();
      if (!port || port > 65535) {
        link.update({}, ThunderboltLink::tr("Invalid server port"));
        return;
      }
      // A fresh instance name makes address changes visible even with a cached SRV record.
      const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces).toUtf8();
      const auto ip = address.section('%', 0, 0).toLatin1();
      const auto name = Settings::value(Settings::Core::ComputerName).toString().toUtf8().left(240);
      TXTRecordRef txt;
      TXTRecordCreate(&txt, 0, nullptr);
      auto error = TXTRecordSetValue(&txt, "ip6", ip.size(), ip.constData());
      if (!error)
        error = TXTRecordSetValue(&txt, "name", name.size(), name.constData());
      if (!error)
        error = DNSServiceRegister(
            &operation.ref, 0, index, id.constData(), serviceType, "local.", nullptr, qToBigEndian(quint16(port)),
            TXTRecordGetLength(&txt), TXTRecordGetBytesPtr(&txt), registered, this
        );
      TXTRecordDeallocate(&txt);
      serverPort = quint16(port);
      operation.watch(error, failure());
    } else {
      link.update({}, ThunderboltLink::tr("Looking for a Thunderbolt server…"));
      operation.watch(DNSServiceBrowse(&operation.ref, 0, index, serviceType, "local.", browse, this), failure());
    }
  }

  ThunderboltLink &link;
  const uint32_t interfaceIndex;
  const QString address;

private:
  Operation operation;
  std::unique_ptr<Operation> resolver;
  QSet<QByteArray> instances;
  quint16 serverPort = 0;

  std::function<void(int)> failure()
  {
    // Never deallocate DNSServiceRef inside its callback.
    return [this](int error) { QTimer::singleShot(0, this, [this, error] { link.failed(error); }); };
  }

  static void registered(
      DNSServiceRef, DNSServiceFlags, DNSServiceErrorType error, const char *, const char *, const char *, void *context
  )
  {
    auto &self = *static_cast<Discovery *>(context);
    if (error)
      return self.failure()(error);
    self.link.update({self.address, self.serverPort}, ThunderboltLink::tr("Thunderbolt server ready"));
  }

  static void browse(
      DNSServiceRef, DNSServiceFlags flags, uint32_t index, DNSServiceErrorType error, const char *name, const char *,
      const char *, void *context
  )
  {
    auto &self = *static_cast<Discovery *>(context);
    if (error)
      return self.failure()(error);
    if (index != self.interfaceIndex)
      return;
    if (flags & kDNSServiceFlagsAdd)
      self.instances.insert(name);
    else
      self.instances.remove(name);
    if (flags & kDNSServiceFlagsMoreComing)
      return;
    self.resolver.reset();
    if (self.instances.size() != 1) {
      self.link.update(
          {}, self.instances.isEmpty() ? ThunderboltLink::tr("Looking for a Thunderbolt server…")
                                       : ThunderboltLink::tr("Multiple servers found. Select Manual to choose one.")
      );
      return;
    }
    self.resolver = std::make_unique<Operation>();
    auto &query = *self.resolver;
    query.watch(
        DNSServiceResolve(
            &query.ref, 0, index, self.instances.constBegin()->constData(), serviceType, "local.", resolve, &self
        ),
        self.failure()
    );
  }

  static void resolve(
      DNSServiceRef, DNSServiceFlags, uint32_t index, DNSServiceErrorType error, const char *, const char *,
      uint16_t port, uint16_t length, const unsigned char *txt, void *context
  )
  {
    auto &self = *static_cast<Discovery *>(context);
    if (error)
      return self.failure()(error);
    if (index != self.interfaceIndex)
      return;
    const auto field = [&](const char *key) {
      uint8_t size = 0;
      auto value = static_cast<const char *>(TXTRecordGetValuePtr(length, txt, key, &size));
      return value ? QString::fromUtf8(value, size) : QString();
    };
    // Discovery supplies routing only. The existing TLS fingerprint flow authenticates the peer.
    const auto remote = scopedAddress(QHostAddress(field("ip6")));
    if (remote.isEmpty() || remote == self.address || !port) {
      self.link.update({}, ThunderboltLink::tr("Invalid Thunderbolt server address"));
      return;
    }
    self.link.update(
        {remote, qFromBigEndian(port)}, ThunderboltLink::tr("Thunderbolt server found"), field("name").simplified()
    );
  }
};

ThunderboltLink::ThunderboltLink(QObject *parent) : QObject(parent)
{
  m_retry.setSingleShot(true);
  connect(&m_retry, &QTimer::timeout, this, &ThunderboltLink::refresh);
  connect(&m_monitor, &NetworkMonitor::networkChanged, this, &ThunderboltLink::refresh);
}

ThunderboltLink::~ThunderboltLink() = default;

void ThunderboltLink::start(bool server)
{
  m_server = server;
  m_active = true;
  m_monitor.startMonitoring();
}

void ThunderboltLink::stop()
{
  m_active = false;
  m_power.setCableConnected(false);
  m_retry.stop();
  m_monitor.stopMonitoring();
  m_discovery.reset();
  update({}, {});
}

void ThunderboltLink::update(Endpoint endpoint, const QString &status, const QString &peer)
{
  const bool changed = endpoint != m_endpoint;
  m_endpoint = endpoint;
  m_status = status;
  m_peer = peer;
  Q_EMIT statusChanged();
  if (changed && m_active)
    Q_EMIT endpointChanged();
}

void ThunderboltLink::failed(int error)
{
  m_discovery.reset();
  update({}, ThunderboltLink::tr("Bonjour unavailable (%1). Check Local Network access.").arg(error));
  if (error != kDNSServiceErr_PolicyDenied)
    m_retry.start(5000);
}

void ThunderboltLink::refresh()
{
  if (!m_active)
    return;
  if (!Settings::value(Settings::Security::TlsEnabled).toBool() ||
      (m_server && !Settings::value(Settings::Security::CheckPeers).toBool())) {
    m_power.setCableConnected(false);
    m_discovery.reset();
    update({}, ThunderboltLink::tr("Enable TLS and peer fingerprint checks in Settings"));
    return;
  }
  const auto interface = QNetworkInterface::interfaceFromName(bridge);
  // IFF_RUNNING may remain set on a bridge with no active member.
  const auto state = SCDynamicStoreCopyValue(nullptr, CFSTR("State:/Network/Interface/bridge0/Link"));
  const bool active = state && CFGetTypeID(state) == CFDictionaryGetTypeID() &&
                      CFDictionaryGetValue(static_cast<CFDictionaryRef>(state), kSCPropNetLinkActive) == kCFBooleanTrue;
  if (state)
    CFRelease(state);
  m_power.setCableConnected(active);
  QString local;
  if (active && interface.index() > 0 && interface.flags().testFlag(QNetworkInterface::IsUp) &&
      interface.flags().testFlag(QNetworkInterface::IsRunning)) {
    for (const auto &entry : interface.addressEntries()) {
      local = scopedAddress(entry.ip());
      if (!local.isEmpty())
        break;
    }
  }
  if (m_discovery && m_discovery->interfaceIndex == uint32_t(interface.index()) && m_discovery->address == local)
    return;
  m_retry.stop();
  m_discovery.reset();
  update(
      {},
      local.isEmpty() ? ThunderboltLink::tr("Waiting for Thunderbolt cable…") : ThunderboltLink::tr("Starting Bonjour…")
  );
  if (!local.isEmpty())
    m_discovery = std::make_unique<Discovery>(*this, interface.index(), local);
}
} // namespace deskflow::gui
