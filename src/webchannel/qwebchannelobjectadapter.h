// Copyright (C) 2026 Menlo Systems GmbH, author Arno Rehn <a.rehn@menlosystems.com>
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only
// Qt-Security score:significant reason:default

#ifndef QWEBCHANNELOBJECTADAPTER_H
#define QWEBCHANNELOBJECTADAPTER_H

#include <QtWebChannel/qwebchannelglobal.h>

#include <QtCore/qjsonvalue.h>
#include <QtCore/qproperty.h>
#include <QtCore/qspan.h>
#include <QtCore/qvariant.h>

#include <memory>
#include <optional>

QT_BEGIN_NAMESPACE

class QMetaMethod;
class QMetaProperty;
class QObject;
class QWebChannel;
class QWebChannelObjectAdapterPrivate;

class Q_WEBCHANNEL_EXPORT QWebChannelObjectAdapter
{
    Q_DISABLE_COPY_MOVE(QWebChannelObjectAdapter)
public:
    QWebChannelObjectAdapter();
    virtual ~QWebChannelObjectAdapter();

    QWebChannel *channel() const;

    virtual const QMetaObject *metaObject(const QObject *object);

    virtual QVariant readProperty(const QObject *object, const QMetaProperty &property);
    virtual bool writeProperty(QObject *object, const QMetaProperty &property,
                               const QVariant &value);
    virtual QUntypedBindable bindable(QObject *object, const QMetaProperty &property);

    virtual QVariant invokeMethod(QObject *object, const QMetaMethod &method,
                                  QSpan<QVariant> arguments);
    virtual bool canDeleteObject(const QObject *object);

    virtual bool connectSignal(const QObject *object, int signalIndex);
    virtual void disconnectSignal(const QObject *object, int signalIndex);
    virtual void adjustSignalArguments(const QObject *object, int signalIndex,
                                       QVariantList &arguments);

    virtual QObject *wrapObject(QObject *object);
    virtual QObject *unwrapObject(QObject *object);
    virtual std::optional<QJsonValue> toJsonValue(const QVariant &value);

protected:
    void emitSignal(const QObject *object, int signalIndex, const QVariantList &arguments);

    virtual void virtual_hook(int id, void *data);

private:
    friend class QWebChannel;
    friend class QWebChannelPrivate;

    std::unique_ptr<QWebChannelObjectAdapterPrivate> d;
};

QT_END_NAMESPACE

#endif // QWEBCHANNELOBJECTADAPTER_H
