// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once

#include <QDialog>

class ThunderboltPowerDialog final : public QDialog
{
  Q_OBJECT
public:
  ThunderboltPowerDialog(QWidget *parent, bool client);
};
