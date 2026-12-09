// Copyright (C) 2026 Menlo Systems GmbH, author Arno Rehn <a.rehn@menlosystems.com>
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only
// Qt-Security score:significant reason:default

#ifndef QWEBCHANNELOBJECTADAPTER_P_H
#define QWEBCHANNELOBJECTADAPTER_P_H

//
//  W A R N I N G
//  -------------
//
// This file is not part of the Qt API.  It exists purely as an
// implementation detail.  This header file may change from version to
// version without notice, or even be removed.
//
// We mean it.
//

#include "qwebchannelobjectadapter.h"

QT_BEGIN_NAMESPACE

class QWebChannelObjectAdapterPrivate
{
public:
    QWebChannel *channel = nullptr;
};

QT_END_NAMESPACE

#endif // QWEBCHANNELOBJECTADAPTER_P_H
