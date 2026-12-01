// Copyright (C) 2019 Klarälvdalens Datakonsult AB, a KDAB Group company, info@kdab.com, author Milian Wolff <milian.wolff@kdab.com>
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only
// Qt-Security score:significant reason:default

#ifndef QTWEBCHANNEL_SIGNALHANDLER_P_H
#define QTWEBCHANNEL_SIGNALHANDLER_P_H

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

#include <QObject>
#include <QHash>
#include <QList>
#include <QMetaMethod>
#include <QDebug>
#include <QThread>

QT_BEGIN_NAMESPACE

static const int s_destroyedSignalIndex = QObject::staticMetaObject.indexOfMethod("destroyed(QObject*)");
static const int s_destroyedCloneSignalIndex = QObject::staticMetaObject.indexOfMethod("destroyed()");

/**
 * The signal handler is similar to QSignalSpy, but geared towards the usecase of the web channel.
 *
 * It allows connecting to any number of signals of arbitrary objects and forwards the signal
 * invocations to the Receiver by calling its signalEmitted function, which takes the object,
 * signal index and a QVariantList of arguments.
 */
template<class Receiver>
class SignalHandler : public QObject
{
    Q_DISABLE_COPY(SignalHandler)
public:
    SignalHandler(Receiver *receiver, QObject *parent = 0);

    /**
     * Subscribe @p owner to a signal of @p object identified by @p signalIndex.
     *
     * The handler connects to the signal only once. Each owner's subscriptions
     * are counted separately, so that an owner can only release what it holds.
     */
    void connectTo(const QObject *object, const int signalIndex, const QObject *owner);

    /**
     * Release one subscription of @p owner to the given signal.
     *
     * When no owner holds the signal anymore, the connection is disconnected.
     * Does nothing when @p owner holds no subscription to the signal.
     */
    void disconnectFrom(const QObject *object, const int signalIndex, const QObject *owner);

    /**
     * @internal
     *
     * Custom implementation of qt_metacall which calls dispatch() for connected signals.
     */
    int qt_metacall(QMetaObject::Call call, int methodId, void **args) override;

    /**
     * Fully remove and disconnect an object from handler
     */
    void remove(const QObject *object);

    /**
     * Release every subscription held by @p owner, no matter how many times
     * it subscribed.
     */
    void releaseAll(const QObject *owner);

private:
    /**
     * Exctract the arguments of a signal call and pass them to the receiver.
     *
     * The @p argumentData is converted to a QVariantList and then passed to the receiver's
     * signalEmitted method.
     */
    void dispatch(const QObject *object, const int signalIdx, void **argumentData);

    void setupSignalArgumentTypes(const QMetaObject *metaObject, const QMetaMethod &signal);

    friend class TestWebChannel;

    Receiver *m_receiver;

    // maps meta object -> signalIndex -> list of arguments
    // NOTE: This data is "leaked" on disconnect until deletion of the handler, is this a problem?
    typedef QList<int> ArgumentTypeList;
    typedef QHash<int, ArgumentTypeList> SignalArgumentHash;
    QHash<const QMetaObject *, SignalArgumentHash > m_signalArgumentTypes;

    /*
     * Tracks who holds a subscription to object signals.
     *
     * Maps object -> signalIndex -> connection and the owners holding it.
     *
     * Note that the handler is connected to the signal only once, whereas several
     * owners may hold it, each possibly more than once.
     */
    struct Holder {
        const QObject *owner;
        int count;
    };
    struct Subscription {
        QMetaObject::Connection connection;
        // Usually a single holder (the receiver or one client)
        QVarLengthArray<Holder, 1> holders;

        qsizetype indexOfHolder(const QObject *owner) const {
            for (qsizetype i = 0; i < holders.size(); ++i) {
                if (holders.at(i).owner == owner)
                    return i;
            }
            return -1;
        }
        int heldBy(const QObject *owner) const {
            const qsizetype i = indexOfHolder(owner);
            return i < 0 ? 0 : holders.at(i).count;
        }
    };

    typedef QHash<int, Subscription> SignalConnectionHash;
    typedef QHash<const QObject*, SignalConnectionHash> ConnectionHash;
    ConnectionHash m_connectionsCounter;
    QHash<const QObject *, QSet<const QObject *>> m_subscribedObjectsByClient;
};

template<class Receiver>
SignalHandler<Receiver>::SignalHandler(Receiver *receiver, QObject *parent)
    : QObject(parent)
    , m_receiver(receiver)
{
    // we must know the arguments of a destroyed signal for the global static meta object of QObject
    // otherwise, we might end up with missing m_signalArgumentTypes information in dispatch
    setupSignalArgumentTypes(&QObject::staticMetaObject, QObject::staticMetaObject.method(s_destroyedSignalIndex));
}

/**
 * Find and return the signal of index @p signalIndex in the meta object of @p object and return it.
 *
 * The return value is also verified to ensure it is a signal.
 */
inline QMetaMethod findSignal(const QMetaObject *metaObject, const int signalIndex)
{
    QMetaMethod signal = metaObject->method(signalIndex);
    if (!signal.isValid()) {
        qWarning("Cannot find signal with index %d of object %s", signalIndex, metaObject->className());
        return QMetaMethod();
    }
    if (signal.methodType() != QMetaMethod::Signal) {
        qWarning("Method with index %d of object %s is not a signal.",
                 signalIndex, metaObject->className());
        return QMetaMethod();
    }
    return signal;
}

template<class Receiver>
void SignalHandler<Receiver>::connectTo(const QObject *object, const int signalIndex,
                                        const QObject *owner)
{
    const QMetaObject *metaObject = object->metaObject();
    const QMetaMethod &signal = findSignal(metaObject, signalIndex);
    if (!signal.isValid()) {
        return;
    }

    Subscription *subscription = nullptr;
    if (auto objectIt = m_connectionsCounter.find(object); objectIt != m_connectionsCounter.end()) {
        if (auto signalIt = objectIt->find(signalIndex); signalIt != objectIt->end())
            subscription = &*signalIt;
    }

    if (!subscription || !subscription->connection) {
        static const int memberOffset = QObject::staticMetaObject.methodCount();
        QMetaObject::Connection connection = QMetaObject::connect(object, signal.methodIndex(),
                                                                  this, memberOffset + signalIndex,
                                                                  Qt::AutoConnection, 0);
        if (!connection) {
            qWarning() << "SignalHandler: QMetaObject::connect returned false. Unable to connect to"
                       << object << signal.name() << signal.methodSignature();
            return;
        }
        subscription = &m_connectionsCounter[object][signalIndex];
        subscription->connection = std::move(connection);
        setupSignalArgumentTypes(metaObject, signal);
    }
    const qsizetype i = subscription->indexOfHolder(owner);
    if (i < 0)
        subscription->holders.append({owner, 1});
    else
        ++subscription->holders[i].count;

    if (owner != m_receiver)
        m_subscribedObjectsByClient[owner].insert(object);
}

template<class Receiver>
void SignalHandler<Receiver>::setupSignalArgumentTypes(const QMetaObject *metaObject, const QMetaMethod &signal)
{
    if (m_signalArgumentTypes.value(metaObject).contains(signal.methodIndex())) {
        return;
    }
    // find the type ids of the signal parameters, see also QSignalSpy::initArgs
    QList<int> args;
    args.reserve(signal.parameterCount());
    for (int i = 0; i < signal.parameterCount(); ++i) {
        int tp = signal.parameterType(i);
        if (tp == QMetaType::UnknownType) {
            qWarning("Don't know how to handle '%s', use qRegisterMetaType to register it.",
                    signal.parameterNames().at(i).constData());
        }
        args << tp;
    }

    m_signalArgumentTypes[metaObject][signal.methodIndex()] = args;
}

template<class Receiver>
void SignalHandler<Receiver>::dispatch(const QObject *object, const int signalIdx, void **argumentData)
{
    Q_ASSERT(m_signalArgumentTypes.contains(object->metaObject()));
    const QHash<int, QList<int>> &objectSignalArgumentTypes = m_signalArgumentTypes.value(object->metaObject());
    QHash<int, QList<int>>::const_iterator signalIt = objectSignalArgumentTypes.constFind(signalIdx);
    if (signalIt == objectSignalArgumentTypes.constEnd()) {
        // not connected to this signal, skip
        return;
    }
    const QList<int> &argumentTypes = *signalIt;
    QVariantList arguments;
    arguments.reserve(argumentTypes.size());
    // TODO: basic overload resolution based on number of arguments?
    for (int i = 0; i < argumentTypes.size(); ++i) {
        const QMetaType::Type type = static_cast<QMetaType::Type>(argumentTypes.at(i));
        QVariant arg;
        if (type == QMetaType::QVariant) {
            arg = *reinterpret_cast<QVariant *>(argumentData[i + 1]);
        } else {
            arg = QVariant(QMetaType(type), argumentData[i + 1]);
        }
        arguments.append(arg);
    }
    m_receiver->signalEmitted(object, signalIdx, arguments);
}

template<class Receiver>
void SignalHandler<Receiver>::disconnectFrom(const QObject *object, const int signalIndex,
                                             const QObject *owner)
{
    auto objectIt = m_connectionsCounter.find(object);
    if (objectIt == m_connectionsCounter.end())
        return;
    auto signalIt = objectIt->find(signalIndex);
    if (signalIt == objectIt->end())
        return;

    Subscription &subscription = *signalIt;
    const qsizetype i = subscription.indexOfHolder(owner);
    if (i < 0)
        return; // owner holds nothing to release
    if (--subscription.holders[i].count == 0)
        subscription.holders.removeAt(i);

    if (owner != m_receiver) {
        const bool noSubscriptionLeftOnObject =
                std::none_of(objectIt->cbegin(), objectIt->cend(),
                             [owner](const Subscription &other) {
                                 return other.indexOfHolder(owner) >= 0;
                             });
        if (noSubscriptionLeftOnObject) {
            auto ownerIt = m_subscribedObjectsByClient.find(owner);
            if (ownerIt != m_subscribedObjectsByClient.end()) {
                ownerIt->remove(object);
                if (ownerIt->isEmpty())
                    m_subscribedObjectsByClient.erase(ownerIt);
            }
        }
    }

    if (subscription.holders.isEmpty()) {
        QObject::disconnect(subscription.connection);
        objectIt->erase(signalIt);
        if (objectIt->isEmpty())
            m_connectionsCounter.erase(objectIt);
    }
}

template<class Receiver>
int SignalHandler<Receiver>::qt_metacall(QMetaObject::Call call, int methodId, void **args)
{
    methodId = QObject::qt_metacall(call, methodId, args);
    if (methodId < 0)
        return methodId;

    if (call == QMetaObject::InvokeMetaMethod) {
        const QObject *object = sender();
        Q_ASSERT(object);
        Q_ASSERT(QThread::currentThread() == object->thread());
        Q_ASSERT(senderSignalIndex() == methodId);
        Q_ASSERT(m_connectionsCounter.contains(object));
        Q_ASSERT(m_connectionsCounter.value(object).contains(methodId));

        dispatch(object, methodId, args);

        return -1;
    }
    return methodId;
}

template<class Receiver>
void SignalHandler<Receiver>::remove(const QObject *object)
{
    for (Subscription &subscription : m_connectionsCounter.take(object))
        QObject::disconnect(subscription.connection);

    for (auto it = m_subscribedObjectsByClient.begin();
         it != m_subscribedObjectsByClient.end();) {
        it->remove(object);
        it = it->isEmpty() ? m_subscribedObjectsByClient.erase(it) : std::next(it);
    }
}
template<class Receiver>
void SignalHandler<Receiver>::releaseAll(const QObject *owner)
{
    const QSet<const QObject *> objects = m_subscribedObjectsByClient.take(owner);
    for (const QObject *object : objects) {
        auto objectIt = m_connectionsCounter.find(object);
        if (objectIt == m_connectionsCounter.end())
            continue;
        for (auto signalIt = objectIt->begin(); signalIt != objectIt->end();) {
            Subscription &subscription = *signalIt;
            const qsizetype i = subscription.indexOfHolder(owner);
            if (i < 0) {
                ++signalIt;
                continue;
            }
            subscription.holders.removeAt(i);
            if (subscription.holders.isEmpty()) {
                QObject::disconnect(subscription.connection);
                signalIt = objectIt->erase(signalIt);
            } else {
                ++signalIt;
            }
        }
        if (objectIt->isEmpty())
            m_connectionsCounter.erase(objectIt);
    }
}

QT_END_NAMESPACE

#endif // QTWEBCHANNEL_SIGNALHANDLER_P_H
