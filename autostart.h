#ifndef AUTOSTART_H
#define AUTOSTART_H

#include <QString>

namespace AutoStart {
bool isEnabled();
bool setEnabled(bool enabled, QString *error = nullptr);
}

#endif
