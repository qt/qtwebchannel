// Copyright (C) 2026 Menlo Systems GmbH, author Arno Rehn <a.rehn@menlosystems.com>
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only
// Qt-Security score:significant reason:default

#include "qwebchannelobjectadapter.h"
#include "qwebchannelobjectadapter_p.h"
#include "qmetaobjectpublisher_p.h"
#include "qwebchannel.h"
#include "qwebchannel_p.h"

#include <QtCore/qdebug.h>
#include <QtCore/qmetaobject.h>
#include <QtCore/qvarlengtharray.h>

#include <QtCore/private/qmetaobject_p.h>

QT_BEGIN_NAMESPACE

namespace {

// Whether a member declared by enclosing is a member of the class of object,
// so that the default implementations may access it on the object itself.
bool isOwnMember(const QObject *object, const QMetaObject *enclosing)
{
    return object && enclosing && object->metaObject()->inherits(enclosing);
}

QMetaObjectPublisher *publisherOf(QWebChannel *channel)
{
    return channel ? QWebChannelPrivate::get(channel)->publisher : nullptr;
}

} // namespace

/*!
    \class QWebChannelObjectAdapter
    \inmodule QtWebChannel
    \since 6.14
    \brief Defines how a QWebChannel accesses the objects it publishes.

    A QWebChannel accesses the objects it publishes only through its object
    adapter: it asks the adapter for the metaobject of an object, and it reads
    and writes properties, invokes methods and connects to signals through the
    adapter. The default implementations access the object itself, so a
    channel without an adapter publishes each object as its class declares it.

    Subclass QWebChannelObjectAdapter and set it with
    QWebChannel::setObjectAdapter() to give the clients of a channel a
    different view of the objects: for example to hide members, to refuse
    writes, to add members that the class does not have, or to publish a
    wrapper object in place of an object.

    \section1 Consistency

    The channel hands to the adapter only members of the metaobject that
    metaObject() returned for the object: each QMetaProperty, QMetaMethod and
    index the adapter gets comes from that metaobject. So an adapter that
    returns its own metaobject must handle the members that the class of the
    object does not have. The default implementations refuse such a member
    with a warning, because they can only access the members of the object's
    class.

    The channel tracks the destruction of an object with the object's own
    QObject::destroyed() signal and does not ask the adapter for it.

    \section1 Adding Signals

    The default connectSignal() connects to the signal of the object itself.
    It does so only if the class of the object has a signal at the same index
    with the same signature as the signal that metaObject() publishes there.
    This holds for all signals if metaObject() returns the metaobject of the
    object or of one of its base classes.

    To publish a signal that the object lacks, reimplement connectSignal()
    and disconnectSignal(): handle the indexes of the added signals, pass all
    other indexes to the default implementations, and report each emission
    of an added signal with emitSignal().

    An added signal can also be the notify signal of an added property. The
    channel then sends a property update for each emission, with the value
    that readProperty() returns.

    \section1 Threads

    The channel calls the adapter from its own thread. It calls
    connectSignal(), disconnectSignal() and adjustSignalArguments() also
    from the thread of an object that lives in a different thread.

    \sa QWebChannel::setObjectAdapter()
*/

/*!
    Constructs an object adapter.
*/
QWebChannelObjectAdapter::QWebChannelObjectAdapter()
    : d(std::make_unique<QWebChannelObjectAdapterPrivate>())
{
}

/*!
    Destroys the object adapter.

    If the adapter is set on a channel, the channel goes back to the default
    behavior.
*/
QWebChannelObjectAdapter::~QWebChannelObjectAdapter()
{
    if (d->channel)
        QWebChannelPrivate::get(d->channel)->detachAdapter(this);
}

/*!
    Returns the channel the adapter is set on, or \nullptr.

    \sa QWebChannel::setObjectAdapter()
*/
QWebChannel *QWebChannelObjectAdapter::channel() const
{
    return d->channel;
}

/*!
    Returns the metaobject that the channel publishes for \a object.

    The channel sends the properties, methods, signals and enumerators of the
    returned metaobject to its clients. The metaobject must stay the same for
    as long as the object is published, and it must stay valid for as long
    as any object uses it.

    The default implementation returns \c{object->metaObject()}.
*/
const QMetaObject *QWebChannelObjectAdapter::metaObject(const QObject *object)
{
    return object ? object->metaObject() : nullptr;
}

/*!
    Returns the value of \a property of \a object.

    The default implementation reads the property of the object. It refuses
    a property that the class of \a object does not declare and returns an
    invalid QVariant.
*/
QVariant QWebChannelObjectAdapter::readProperty(const QObject *object,
                                                const QMetaProperty &property)
{
    if (!isOwnMember(object, property.enclosingMetaObject())) {
        qWarning() << "Cannot read property" << property.name() << "of" << object
                   << ": the class of the object does not declare it.";
        return QVariant();
    }
    return property.read(object);
}

/*!
    Writes \a value to \a property of \a object and returns whether that
    succeeded.

    \a value has the type of the property. The channel does not call this
    function if it cannot convert the value of the client to that type.

    The default implementation writes the property of the object. It refuses
    a property that the class of \a object does not declare.
*/
bool QWebChannelObjectAdapter::writeProperty(QObject *object, const QMetaProperty &property,
                                             const QVariant &value)
{
    if (!isOwnMember(object, property.enclosingMetaObject())) {
        qWarning() << "Cannot write property" << property.name() << "of" << object
                   << ": the class of the object does not declare it.";
        return false;
    }
    return property.write(object, value);
}

/*!
    Returns the bindable of \a property of \a object.

    The channel observes the bindable of a property that has no notify signal
    but is bindable. Return an invalid QUntypedBindable if the channel cannot
    observe the property.

    The default implementation returns the bindable of the property of the
    object. It refuses a property that the class of \a object does not
    declare.
*/
QUntypedBindable QWebChannelObjectAdapter::bindable(QObject *object,
                                                    const QMetaProperty &property)
{
    if (!isOwnMember(object, property.enclosingMetaObject())) {
        qWarning() << "Cannot observe property" << property.name() << "of" << object
                   << ": the class of the object does not declare it.";
        return QUntypedBindable();
    }
    return property.bindable(object);
}

/*!
    Invokes \a method on \a object with \a arguments and returns the result.

    \a arguments holds one value for each parameter of the method, converted
    to the type of the parameter. A parameter of type QVariant takes its value
    as is. The channel does not call this function if it cannot convert an
    argument. The channel sends the result to the client; a result that holds
    a QFuture is sent when the future finishes.

    The default implementation invokes the method of the object. It refuses
    a method that the class of \a object does not declare.
*/
QVariant QWebChannelObjectAdapter::invokeMethod(QObject *object, const QMetaMethod &method,
                                                QSpan<QVariant> arguments)
{
    if (!isOwnMember(object, method.enclosingMetaObject())) {
        qWarning() << "Cannot invoke" << method.methodSignature() << "on" << object
                   << ": the class of the object does not declare it.";
        return QVariant();
    }
    if (arguments.size() != method.parameterCount()) {
        qWarning() << "Cannot invoke" << method.methodSignature() << "on" << object << ':'
                   << arguments.size() << "arguments given, but the method takes"
                   << method.parameterCount() << '.';
        return QVariant();
    }

    // a good value for the number of arguments we'll preallocate in QVLA
    constexpr qsizetype ArgumentCount = 16;

    const qsizetype count = method.parameterCount() + 1;
    QVarLengthArray<const char *, ArgumentCount> names(count);
    QVarLengthArray<void *, ArgumentCount> parameters(count);
    QVarLengthArray<const QtPrivate::QMetaTypeInterface *, ArgumentCount> metaTypes(count);

    // start with the formal parameters
    for (qsizetype i = 0; i < count - 1; ++i) {
        const QMetaType type = method.parameterMetaType(i);
        QVariant &argument = arguments[i];
        if (argument.metaType() == type) {
            parameters[i + 1] = argument.data();
        } else if (type == QMetaType::fromType<QVariant>()) {
            parameters[i + 1] = &argument;
        } else {
            qWarning() << "Cannot invoke" << method.methodSignature() << "on" << object
                       << ": argument" << i << "is a" << argument.metaType().name()
                       << "and not a" << type.name() << '.';
            return QVariant();
        }
        names[i + 1] = type.name();
        metaTypes[i + 1] = type.iface();
    }

    // now, the return type
    QVariant result;
    const QMetaType returnType = method.returnMetaType();
    names[0] = returnType.name();
    metaTypes[0] = returnType.iface();
    if (int id = returnType.id(); id != QMetaType::Void) {
        // Only init variant with return type if its not a variant itself,
        // which would lead to nested variants which is not what we want.
        if (id == QMetaType::QVariant) {
            parameters[0] = &result;
        } else {
            result = QVariant(returnType);
            parameters[0] = result.data();
        }
    } else {
        parameters[0] = nullptr;
    }

    // make the call
    QMetaMethodInvoker::InvokeFailReason r =
            QMetaMethodInvoker::invokeImpl(method, object, Qt::AutoConnection,
                                           parameters.size(), parameters.constData(),
                                           names.constData(), metaTypes.constData());

    if (r == QMetaMethodInvoker::InvokeFailReason::None)
        return result;

    // print warnings for failures to match
    if (int(r) >= int(QMetaMethodInvoker::InvokeFailReason::FormalParameterMismatch)) {
        int n = int(r) - int(QMetaMethodInvoker::InvokeFailReason::FormalParameterMismatch);
        QByteArray callee = object->metaObject()->className() + QByteArrayView("::")
                + method.methodSignature();
        qWarning() << "Cannot convert formal parameter" << n << "from" << names[n + 1]
                   << "in call to" << callee.constData();
    }

    return QJsonValue();
}

/*!
    Returns whether a client may delete \a object.

    A client deletes an object by calling its \c deleteLater() method. The
    channel deletes only objects that it published as the result of a method
    or a property, and only if this function returns \c true.

    The default implementation returns \c true.
*/
bool QWebChannelObjectAdapter::canDeleteObject(const QObject *object)
{
    Q_UNUSED(object);
    return true;
}

/*!
    Connects to the signal at \a signalIndex of the metaobject that
    metaObject() returns for \a object, and returns whether that succeeded.

    The channel calls this function once for each signal of an object, when
    the first client or the channel itself subscribes to the signal. The
    channel subscribes to the notify signal of each property it publishes.
    Further subscriptions do not call this function again until
    disconnectSignal() ends the connection.

    While connected, report each emission of the signal with emitSignal().
    The channel records the subscription only after this function returns,
    so it drops emissions that are reported from within this function. If
    this function returns \c false, the subscription fails, and the channel
    does not call disconnectSignal() for the signal.

    Reimplement this function together with disconnectSignal() to publish
    signals that the object lacks, and pass the indexes of all other signals
    to the default implementation. See \l{Adding Signals}.

    The default implementation connects to the signal of \a object itself.
    It refuses the signal unless the class of \a object has a signal at
    \a signalIndex with the same signature as the signal at \a signalIndex of
    the metaobject that metaObject() returns.

    \sa disconnectSignal(), emitSignal()
*/
bool QWebChannelObjectAdapter::connectSignal(const QObject *object, int signalIndex)
{
    QMetaObjectPublisher *publisher = publisherOf(d->channel);
    if (!publisher) {
        qWarning() << "Cannot connect to signal" << signalIndex << "of" << object
                   << ": the adapter is not set on a channel.";
        return false;
    }

    const QMetaObject *published = metaObject(object);
    if (published != object->metaObject()) {
        const QMetaMethod signal = published ? published->method(signalIndex) : QMetaMethod();
        const QMetaMethod own = object->metaObject()->method(signalIndex);
        if (own.methodType() != QMetaMethod::Signal
                || own.methodSignature() != signal.methodSignature()) {
            qWarning() << "Cannot connect to signal" << signal.methodSignature() << "of"
                       << object << ": the object has no such signal at index"
                       << signalIndex << '.';
            return false;
        }
    }

    return publisher->connectObjectSignal(object, signalIndex);
}

/*!
    Disconnects from the signal at \a signalIndex of \a object.

    The channel calls this function only for a signal for which
    connectSignal() returned \c true, when the last subscription to it ends:
    when the last subscribed client unsubscribes or goes away, when the object
    is deregistered or destroyed, or when the channel is destroyed. Release
    what connectSignal() set up for the signal. The channel drops emissions
    that are reported after this call.

    When the object is destroyed, the channel calls this function from the
    QObject::destroyed() signal of the object. So do not access the object
    beyond its identity here.

    Pass the indexes that your connectSignal() passes to the default
    implementation to the default implementation of this function too.

    The default implementation disconnects from the signal of the object.

    \sa connectSignal()
*/
void QWebChannelObjectAdapter::disconnectSignal(const QObject *object, int signalIndex)
{
    if (QMetaObjectPublisher *publisher = publisherOf(d->channel))
        publisher->disconnectObjectSignal(object, signalIndex);
}

/*!
    Adjusts the \a arguments of the signal at \a signalIndex of \a object
    before the channel sends them to its clients.

    The channel calls this function for each emission that it sends, both as
    a signal and as the notify signal of a property update.

    The default implementation does nothing.
*/
void QWebChannelObjectAdapter::adjustSignalArguments(const QObject *object, int signalIndex,
                                                     QVariantList &arguments)
{
    Q_UNUSED(object);
    Q_UNUSED(signalIndex);
    Q_UNUSED(arguments);
}

/*!
    Returns the object that the channel publishes in place of \a object.

    The channel calls this function when it sends an object to a client as
    the result of a method, as the value of a property or as the argument of
    a signal. Return \nullptr to send \c null.

    The default implementation returns \a object.

    \sa unwrapObject()
*/
QObject *QWebChannelObjectAdapter::wrapObject(QObject *object)
{
    return object;
}

/*!
    Returns the object that the channel passes on in place of \a object.

    The channel calls this function when a client passes a published object
    as an argument of a method or as the value of a property. It reverses
    wrapObject().

    The default implementation returns \a object.

    \sa wrapObject()
*/
QObject *QWebChannelObjectAdapter::unwrapObject(QObject *object)
{
    return object;
}

/*!
    Returns the JSON form of \a value, or \c std::nullopt to let the channel
    build it.

    This allows an adapter to cache the JSON form of values that the channel
    sends repeatedly. The channel asks for each value that is not a QObject,
    and for each element of a list or a map. Return \c std::nullopt for a
    value that contains a QObject, such as a list of objects, because the
    channel publishes each object to its clients itself.

    The default implementation returns \c std::nullopt.
*/
std::optional<QJsonValue> QWebChannelObjectAdapter::toJsonValue(const QVariant &value)
{
    Q_UNUSED(value);
    return std::nullopt;
}

/*!
    Reports an emission of the signal at \a signalIndex of \a object with
    \a arguments to the channel.

    \a arguments holds one value for each parameter of the signal. The
    channel passes them through adjustSignalArguments() and sends them to the
    clients that subscribed to the signal, or as part of a property update if
    the signal is the notify signal of a published property. It drops the
    emission if neither a client nor the channel itself subscribed to the
    signal.

    Call this function from the thread of \a object.

    \sa connectSignal()
*/
void QWebChannelObjectAdapter::emitSignal(const QObject *object, int signalIndex,
                                          const QVariantList &arguments)
{
    if (QMetaObjectPublisher *publisher = publisherOf(d->channel))
        publisher->adapterSignalEmitted(object, signalIndex, arguments);
}

/*!
    \internal

    Reserved for extensions of the adapter without breaking binary
    compatibility. The id and data are defined by the extension.
*/
void QWebChannelObjectAdapter::virtual_hook(int id, void *data)
{
    Q_UNUSED(id);
    Q_UNUSED(data);
}

QT_END_NAMESPACE
