// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "ThunderboltPowerDialog.h"
#include "common/Settings.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QLabel>
#include <QVBoxLayout>

ThunderboltPowerDialog::ThunderboltPowerDialog(QWidget *parent, bool client) : QDialog(parent)
{
  using Mac = Settings::Mac;
  setWindowTitle(tr("Thunderbolt power settings"));
  auto *layout = new QVBoxLayout(this);
  layout->addWidget(new QLabel(tr("Applies to this Mac during automatic connection. Screen lock stays in effect.")));
  const auto option = [this](QVBoxLayout *group, const QString &key, const QString &label) {
    auto *box = new QCheckBox(label);
    box->setObjectName(key);
    box->setChecked(Settings::value(key).toBool());
    group->addWidget(box);
    connect(this, &QDialog::accepted, box, [box, key] {
      if (Settings::isWritable() && box->isChecked() != Settings::value(key).toBool())
        Settings::setValue(key, box->isChecked());
    });
    return box;
  };

  auto *display = new QGroupBox(tr("Display"));
  layout->addWidget(display);
  auto *wake = new QVBoxLayout(display);
  option(wake, Mac::WakeOnCable, tr("Wake display on Thunderbolt connection"));
  auto *pointer = option(wake, Mac::WakeOnPointer, tr("Wake display when the remote pointer enters"));
  pointer->setEnabled(client);
  if (!client)
    wake->addWidget(new QLabel(tr("Pointer entry applies only to the Mac receiving input.")));

  auto *sleep = new QGroupBox(tr("System sleep"));
  layout->addWidget(sleep);
  auto *idle = new QVBoxLayout(sleep);
  auto *prevent = option(idle, Mac::PreventIdleSleep, tr("Prevent idle sleep while Thunderbolt is connected"));
  auto *nested = new QVBoxLayout;
  nested->setContentsMargins(22, 0, 0, 0);
  idle->addLayout(nested);
  auto *adapter = option(nested, Mac::OnlyOnAC, tr("Only prevent sleep when connected to a power adapter"));
  adapter->setEnabled(prevent->isChecked());
  connect(prevent, &QCheckBox::toggled, adapter, &QCheckBox::setEnabled);
  display->setEnabled(Settings::isWritable());
  sleep->setEnabled(Settings::isWritable());

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}
