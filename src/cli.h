#pragma once

#include <QStringList>

bool isCliCommand(const char *arg);
int runCli(const QStringList &arguments);
