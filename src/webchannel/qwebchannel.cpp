// Copyright (C) 2016 The Qt Company Ltd.
// Copyright (C) 2016 Klarälvdalens Datakonsult AB, a KDAB Group company, info@kdab.com, author Milian Wolff <milian.wolff@kdab.com>
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only
// Qt-Security score:significant reason:default

#include "qwebchannel.h"
#include "qwebchannel_p.h"
#include "qmetaobjectpublisher_p.h"
#include "qwebchannelabstracttransport.h"
#include "qwebchannelobjectadapter_p.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

QT_BEGIN_NAMESPACE

/*!
    \class QWebChannel

    \inmodule QtWebChannel
    \brief Exposes QObjects to remote HTML clients.
    \since 5.4

    The QWebChannel fills the gap between C++ applications and HTML/JavaScript
    applications. By publishing a QObject derived object to a QWebChannel and
    using the \l{Qt WebChannel JavaScript API}{qwebchannel.js} on the HTML side, one can transparently access
    properties and public slots and methods of the QObject. No manual message
    passing and serialization of data is required, property updates and signal emission
    on the C++ side get automatically transmitted to the potentially remotely running HTML clients.
    On the client side, a JavaScript object will be created for any published C++ QObject. It mirrors the
    C++ object's API and thus is intuitively useable.

    QWebChannel transparently supports QFuture. When a client calls a method that returns a QFuture,
    QWebChannel will send a response with the QFuture result only after the QFuture has finished.

    To change what the clients see of the published objects, for example to hide members or to
    publish a wrapper in place of an object, set a QWebChannelObjectAdapter with
    setObjectAdapter().

    Custom conversion of types to and from JSON is supported by defining converters with
    QMetaType::registerConverter() to and from QJsonValue. Note that custom converters from QJsonValue to a concrete
    type must fail if the QJsonValue does not match the expected format. Otherwise QWebChannel cannot fall back to its
    default conversion mechanisms.
    Custom converters are also available on \l{Qt WebChannel JavaScript API}{the JavaScript side}.

    The C++ QWebChannel API makes it possible to talk to any HTML client, which could run on a local
    or even remote machine. The only limitation is that the HTML client supports the JavaScript
    features used by \c{qwebchannel.js}. As such, one can interact
    with basically any modern HTML browser or standalone JavaScript runtime, such as node.js.

    There also exists a declarative \l{Qt WebChannel QML Types}{WebChannel API}.

    \section1 Objects Reachable from Published Objects

    Publishing an object also publishes every QObject that is reachable from it.
    Whenever a published object exposes a QObject to clients (as the value of a
    property, as a signal argument or as the return value of an invoked method),
    that QObject becomes accessible to the clients with all of its properties,
    signals and public methods, in the same way as an object passed to
    \l registerObject(). The same applies to the QObjects it exposes in turn, so
    clients can access the entire object graph reachable from a registered object.

    Such objects are known to clients under a generated identifier. They are not
    listed in \l registeredObjects(), and they stop being published when they are
    destroyed or when the last client that received them disconnects.

    Only register objects whose entire reachable object graph may be accessed
    by the clients. In particular, never make the QWebChannel or any of its
    transports reachable from a registered object. A client that reaches the
    channel can register and deregister objects and block property updates for
    all clients. A client that reaches another client's transport can send
    messages to that client.

    \sa {Qt WebChannel Standalone Example}, {Qt WebChannel JavaScript API}{JavaScript API},
        QMetaType::registerConverter()
*/

/*!
    \internal

    Remove a destroyed transport object from the list of known transports.
*/
void QWebChannelPrivate::_q_transportDestroyed(QObject *object)
{
    auto it = std::find(transports.begin(), transports.end(), object);
    if (it != transports.end()) {
        auto *transport = *it;
        transports.erase(it);
        publisher->transportRemoved(transport);
    }
}

/*!
    \internal

    Shared code to initialize the QWebChannel from both constructors.
*/
void QWebChannelPrivate::init()
{
    Q_Q(QWebChannel);
    publisher = new QMetaObjectPublisher(q);
    QObject::connect(publisher, SIGNAL(blockUpdatesChanged(bool)),
                     q, SIGNAL(blockUpdatesChanged(bool)));
    defaultAdapter.d->channel = q;
}

/*!
    \internal

    Makes \a newAdapter the adapter of the channel, and the default adapter if
    \a newAdapter is \nullptr.
*/
void QWebChannelPrivate::attachAdapter(QWebChannelObjectAdapter *newAdapter)
{
    Q_Q(QWebChannel);
    if (!newAdapter)
        newAdapter = &defaultAdapter;
    if (adapter != &defaultAdapter)
        adapter->d->channel = nullptr;
    adapter = newAdapter;
    adapter->d->channel = q;
}

/*!
    \internal

    Goes back to the default adapter if \a oldAdapter is the adapter of the
    channel.
*/
void QWebChannelPrivate::detachAdapter(QWebChannelObjectAdapter *oldAdapter)
{
    if (oldAdapter != adapter || oldAdapter == &defaultAdapter)
        return;
    if (publisher->hasPublishedObjects()) {
        qWarning() << "The object adapter of" << q_func()
                   << "is destroyed while the channel publishes objects.";
    }
    attachAdapter(nullptr);
}

/*!
    Constructs the QWebChannel object with the given \a parent.

    Note that a QWebChannel is only fully operational once you connect it to a
    QWebChannelAbstractTransport. The HTML clients also need to be setup appropriately
    using \l{qtwebchannel-javascript.html}{\c qwebchannel.js}.
*/
QWebChannel::QWebChannel(QObject *parent)
: QObject(*(new QWebChannelPrivate), parent)
{
    Q_D(QWebChannel);
    d->init();
}

/*!
    \internal

    Construct a QWebChannel from an ancestor class with the given \a parent.

    \sa QQmlWebChannel
*/
QWebChannel::QWebChannel(QWebChannelPrivate &dd, QObject *parent)
: QObject(dd, parent)
{
    Q_D(QWebChannel);
    d->init();
}

/*!
    Destroys the QWebChannel.
*/
QWebChannel::~QWebChannel()
{
    Q_D(QWebChannel);
    d->publisher->releaseSignalSubscriptions();
    d->attachAdapter(nullptr);
    d->defaultAdapter.d->channel = nullptr;
}

/*!
    Registers a group of objects to the QWebChannel.

    The properties, signals and public invokable methods of the objects are published to the remote clients.
    There, an object with the identifier used as key in the \a objects map is then constructed.

    Any QObject the \a objects exposes to clients is published as well.
    See \l {Objects Reachable from Published Objects}

    \note A current limitation is that objects must be registered before any client is initialized.

    \sa QWebChannel::registerObject(), QWebChannel::deregisterObject(), QWebChannel::registeredObjects()
*/
void QWebChannel::registerObjects(const QHash< QString, QObject * > &objects)
{
    Q_D(QWebChannel);
    const QHash<QString, QObject *>::const_iterator end = objects.constEnd();
    for (QHash<QString, QObject *>::const_iterator it = objects.constBegin(); it != end; ++it) {
        d->publisher->registerObject(it.key(), it.value());
    }
}

/*!
    Returns the map of registered objects that are published to remote clients.

    \sa QWebChannel::registerObjects(), QWebChannel::registerObject(), QWebChannel::deregisterObject()
*/
QHash<QString, QObject *> QWebChannel::registeredObjects() const
{
    Q_D(const QWebChannel);
    return d->publisher->registeredObjects;
}

/*!
    \qmlmethod void WebChannel::registerObject(const string id, QtObject object)

    Registers a single object to the WebChannel.

    The properties, signals and public methods of the \a object are published to the remote clients.
    There, an object with the identifier \a id is then constructed.

    Any QObject that \a object exposes to clients is published as well.
    See \l {Objects Reachable from Published Objects}

    A property that is \c BINDABLE but does not have a \c NOTIFY signal will have working property
    updates on the client side, but no mechanism to register a callback for the change notifications.

    \note A current limitation is that objects must be registered before any client is initialized.

    \sa registerObjects(), deregisterObject(), registeredObjects
*/

/*!
    Registers a single object to the QWebChannel.

    The properties, signals and public methods of the \a object are published to the remote clients.
    There, an object with the identifier \a id is then constructed.

    Any QObject that \a object exposes to clients is published as well.
    See \l {Objects Reachable from Published Objects}

    A property that is \c BINDABLE but does not have a \c NOTIFY signal will have working property
    updates on the client side, but no mechanism to register a callback for the change notifications.

    \note A current limitation is that objects must be registered before any client is initialized.

    \sa QWebChannel::registerObjects(), QWebChannel::deregisterObject(), QWebChannel::registeredObjects()
*/
void QWebChannel::registerObject(const QString &id, QObject *object)
{
    Q_D(QWebChannel);
    d->publisher->registerObject(id, object);
}

/*!
    \qmlmethod void WebChannel::deregisterObject(QtObject object)

    Deregisters the given \a object from the WebChannel.

    Remote clients will receive a \c destroyed signal for the given object.

    \sa registerObjects(), registerObject(), registeredObjects
*/

/*!
    Deregisters the given \a object from the QWebChannel.

    Remote clients will receive a \c destroyed signal for the given object.

    \sa QWebChannel::registerObjects(), QWebChannel::registerObject(), QWebChannel::registeredObjects()
*/
void QWebChannel::deregisterObject(QObject *object)
{
    Q_D(QWebChannel);
    // handling of deregistration is analogously to handling of a destroyed signal
    d->publisher->signalEmitted(object, s_destroyedSignalIndex, QVariantList() << QVariant::fromValue(object));
}

/*!
    \property QWebChannel::blockUpdates

    \brief When set to \c true, updates are blocked and remote clients will not be notified about property changes.

    The changes are recorded and sent to the clients once updates become unblocked again by setting
    this property to \c false. By default, updates are not blocked.
*/

/*!
    \qmlproperty bool WebChannel::blockUpdates

    \brief When set to \c true, updates are blocked and remote clients will not be notified about property changes.

    The changes are recorded and sent to the clients once updates become unblocked again by setting
    this property to \c false. By default, updates are not blocked.
*/
bool QWebChannel::blockUpdates() const
{
    Q_D(const QWebChannel);
    return d->publisher->blockUpdates();
}

void QWebChannel::setBlockUpdates(bool block)
{
    Q_D(QWebChannel);
    d->publisher->setBlockUpdates(block);
}

QBindable<bool> QWebChannel::bindableBlockUpdates()
{
    Q_D(QWebChannel);
    return &d->publisher->blockUpdatesStatus;
}

/*!
    \property QWebChannel::propertyUpdateInterval

    \brief The property update interval.

    This interval can be changed to a different interval in milliseconds by
    setting it to a positive value. Property updates are batched and sent out
    after the interval expires. If set to zero, the updates occurring within a
    single event loop run are batched and sent out on the next run.
    If negative, updates will be sent immediately.
    Default value is 50 milliseconds.
*/

/*!
    \qmlproperty int WebChannel::propertyUpdateInterval

    \brief The property update interval.

    This interval can be changed to a different interval in milliseconds by
    setting it to a positive value. Property updates are batched and sent out
    after the interval expires. If set to zero, the updates occurring within a
    single event loop run are batched and sent out on the next run.
    If negative, updates will be sent immediately.
    Default value is 50 milliseconds.
*/
int QWebChannel::propertyUpdateInterval() const
{
    Q_D(const QWebChannel);
    return d->publisher->propertyUpdateInterval();
}

void QWebChannel::setPropertyUpdateInterval(int ms)
{
    Q_D(QWebChannel);
    d->publisher->setPropertyUpdateInterval(ms);
}

QBindable<int> QWebChannel::bindablePropertyUpdateInterval()
{
    Q_D(QWebChannel);
    return &d->publisher->propertyUpdateIntervalTime;
}

/*!
    \since 6.14

    Sets the \a adapter through which the channel accesses the objects it
    publishes. Pass \nullptr to access the objects directly, which is the
    default.

    The channel does not take ownership of the adapter. An adapter can be set
    on one channel only. Set the adapter before registering objects: the
    channel refuses to change the adapter while it publishes objects.

    \sa objectAdapter(), QWebChannelObjectAdapter
*/
void QWebChannel::setObjectAdapter(QWebChannelObjectAdapter *adapter)
{
    Q_D(QWebChannel);
    if (adapter == objectAdapter())
        return;
    if (adapter && adapter->channel()) {
        qWarning() << "Cannot set the object adapter of" << this
                   << ": the adapter is already set on" << adapter->channel();
        return;
    }
    if (d->publisher->hasPublishedObjects()) {
        qWarning() << "Cannot set the object adapter of" << this
                   << ": the channel already publishes objects.";
        return;
    }
    d->attachAdapter(adapter);
}

/*!
    \since 6.14

    Returns the object adapter of the channel, or \nullptr if none is set.

    \sa setObjectAdapter()
*/
QWebChannelObjectAdapter *QWebChannel::objectAdapter() const
{
    Q_D(const QWebChannel);
    return d->adapter == &d->defaultAdapter ? nullptr : d->adapter;
}

/*!
    Connects the QWebChannel to the given \a transport object.

    The transport object then handles the communication between the C++ application and a remote
    HTML client.

    \sa QWebChannelAbstractTransport, QWebChannel::disconnectFrom()
*/
void QWebChannel::connectTo(QWebChannelAbstractTransport *transport)
{
    Q_D(QWebChannel);
    Q_ASSERT(transport);
    if (!d->transports.contains(transport)) {
        d->transports << transport;
        connect(transport, &QWebChannelAbstractTransport::messageReceived,
                d->publisher, &QMetaObjectPublisher::handleMessage,
                Qt::UniqueConnection);
        connect(transport, SIGNAL(destroyed(QObject*)),
                this, SLOT(_q_transportDestroyed(QObject*)));
    }
}

/*!
    Disconnects the QWebChannel from the \a transport object.

    \sa QWebChannel::connectTo()
*/
void QWebChannel::disconnectFrom(QWebChannelAbstractTransport *transport)
{
    Q_D(QWebChannel);
    const int idx = d->transports.indexOf(transport);
    if (idx != -1) {
        disconnect(transport, 0, this, 0);
        disconnect(transport, 0, d->publisher, 0);
        d->transports.remove(idx);
        d->publisher->transportRemoved(transport);
    }
}

QT_END_NAMESPACE

#include "moc_qwebchannel.cpp"
