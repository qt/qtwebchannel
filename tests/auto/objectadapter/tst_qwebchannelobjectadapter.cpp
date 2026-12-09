// Copyright (C) 2026 Menlo Systems GmbH, author Arno Rehn <a.rehn@menlosystems.com>
// SPDX-License-Identifier: LicenseRef-Qt-Commercial OR GPL-3.0-only

#include <QtTest/QTest>

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QProperty>
#include <QtCore/QRegularExpression>

#include <QtWebChannel/QWebChannel>
#include <QtWebChannel/QWebChannelAbstractTransport>
#include <QtWebChannel/QWebChannelObjectAdapter>

#include <memory>

using namespace Qt::StringLiterals;

// NOTE: keep in sync with the message types of the publisher
enum MessageType {
    TypeSignal = 1,
    TypePropertyUpdate = 2,
    TypeInit = 3,
    TypeIdle = 4,
    TypeInvokeMethod = 6,
    TypeConnectToSignal = 7,
    TypeDisconnectFromSignal = 8,
    TypeSetProperty = 9,
    TypeResponse = 10,
};

class Transport : public QWebChannelAbstractTransport
{
    Q_OBJECT
public:
    using QWebChannelAbstractTransport::QWebChannelAbstractTransport;

    void receive(const QJsonObject &message) { emit messageReceived(message, this); }

    QList<QJsonObject> sent;

public slots:
    void sendMessage(const QJsonObject &message) override { sent.append(message); }
};

class Target : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int value READ value WRITE setValue NOTIFY valueChanged)
    Q_PROPERTY(int level READ level BINDABLE bindableLevel)
public:
    int value() const { return m_value; }
    void setValue(int value)
    {
        if (value == m_value)
            return;
        m_value = value;
        emit valueChanged(value);
    }

    int level() const { return m_level; }
    QBindable<int> bindableLevel() { return &m_level; }

    Q_INVOKABLE int add(int a, int b) { return a + b; }
    Q_INVOKABLE QString text() { return u"text"_s; }
    Q_INVOKABLE QObject *child() { return &m_child; }
    Q_INVOKABLE QObject *create() { return new QObject(this); }
    Q_INVOKABLE void take(QObject *object) { m_taken = object; }

    QObject m_child;
    QObject *m_taken = nullptr;

signals:
    void valueChanged(int value);
    void pinged(const QString &text);

private:
    int m_value = 0;
    QProperty<int> m_level;
};

// The metaobject of Extension adds members to those of Target. A Target is
// published with it, so the object lacks the members that Extension adds.
class Extension : public Target
{
    Q_OBJECT
    Q_PROPERTY(QString extra READ extra NOTIFY extraChanged)
public:
    QString extra() const { return QString(); }

    // Not QObject::deleteLater(), but a method of the same name
    Q_INVOKABLE void deleteLater(int delay) { Q_UNUSED(delay); }

signals:
    void extraChanged();
    void extended(int value);
};

namespace {

const int s_extendedSignal = Extension::staticMetaObject.indexOfSignal("extended(int)");
const int s_pingedSignal = Target::staticMetaObject.indexOfSignal("pinged(QString)");
const int s_valueProperty = Target::staticMetaObject.indexOfProperty("value");
const int s_levelProperty = Target::staticMetaObject.indexOfProperty("level");
const int s_extraProperty = Extension::staticMetaObject.indexOfProperty("extra");
const int s_addMethod = Target::staticMetaObject.indexOfMethod("add(int,int)");
const int s_textMethod = Target::staticMetaObject.indexOfMethod("text()");
const int s_childMethod = Target::staticMetaObject.indexOfMethod("child()");
const int s_createMethod = Target::staticMetaObject.indexOfMethod("create()");
const int s_takeMethod = Target::staticMetaObject.indexOfMethod("take(QObject*)");
const int s_deleteLaterMethod = QObject::staticMetaObject.indexOfMethod("deleteLater()");
const int s_extensionDeleteLaterMethod =
        Extension::staticMetaObject.indexOfMethod("deleteLater(int)");
const int s_destroyedSignal = QObject::staticMetaObject.indexOfSignal("destroyed(QObject*)");

bool isExtensionMember(const QMetaObject *enclosing)
{
    return enclosing == &Extension::staticMetaObject;
}

bool isExtensionSignal(int signalIndex)
{
    return isExtensionMember(Extension::staticMetaObject.method(signalIndex).enclosingMetaObject());
}

} // namespace

// Answers everything itself and records what the channel asks for
class OverridingAdapter : public QWebChannelObjectAdapter
{
public:
    QVariant readProperty(const QObject *, const QMetaProperty &) override
    {
        return 42;
    }

    bool writeProperty(QObject *, const QMetaProperty &, const QVariant &value) override
    {
        written = value;
        return true;
    }

    QVariant invokeMethod(QObject *, const QMetaMethod &method,
                          QSpan<QVariant> arguments) override
    {
        invoked = method.methodSignature();
        invokedArguments = QVariantList(arguments.begin(), arguments.end());
        return u"answered"_s;
    }

    void adjustSignalArguments(const QObject *, int, QVariantList &arguments) override
    {
        arguments = { u"adjusted"_s };
    }

    QVariant written;
    QByteArray invoked;
    QVariantList invokedArguments;
};

// Publishes a Target with the members of Extension
class ExtendingAdapter : public QWebChannelObjectAdapter
{
public:
    const QMetaObject *metaObject(const QObject *) override
    {
        return &Extension::staticMetaObject;
    }

    QVariant readProperty(const QObject *object, const QMetaProperty &property) override
    {
        if (isExtensionMember(property.enclosingMetaObject()))
            return u"extra value"_s;
        return QWebChannelObjectAdapter::readProperty(object, property);
    }

    QVariant invokeMethod(QObject *object, const QMetaMethod &method,
                          QSpan<QVariant> arguments) override
    {
        if (!isExtensionMember(method.enclosingMetaObject()))
            return QWebChannelObjectAdapter::invokeMethod(object, method, arguments);
        invoked.append(method.methodSignature());
        return QVariant();
    }

    bool canDeleteObject(const QObject *) override { return false; }

    bool connectSignal(const QObject *object, int signalIndex) override
    {
        if (!isExtensionSignal(signalIndex))
            return QWebChannelObjectAdapter::connectSignal(object, signalIndex);
        connected.append(signalIndex);
        return true;
    }

    void disconnectSignal(const QObject *object, int signalIndex) override
    {
        if (!isExtensionSignal(signalIndex)) {
            QWebChannelObjectAdapter::disconnectSignal(object, signalIndex);
            return;
        }
        disconnected.append(signalIndex);
    }

    void emitExtended(const QObject *object, int value)
    {
        emitSignal(object, s_extendedSignal, { value });
    }

    QList<QByteArray> invoked;
    QList<int> connected;
    QList<int> disconnected;
};

// Connects to the pinged signal of a Target through the default
// implementation, but then refuses it
class RegrettingAdapter : public QWebChannelObjectAdapter
{
public:
    bool connectSignal(const QObject *object, int signalIndex) override
    {
        const bool connected = QWebChannelObjectAdapter::connectSignal(object, signalIndex);
        return connected && signalIndex != s_pingedSignal;
    }
};

// Publishes a Target with the members of Extension, but leaves them to the
// default implementations
class BareExtendingAdapter : public QWebChannelObjectAdapter
{
public:
    const QMetaObject *metaObject(const QObject *) override
    {
        return &Extension::staticMetaObject;
    }
};

// Publishes a wrapper in place of the child of a Target
class WrappingAdapter : public QWebChannelObjectAdapter
{
public:
    QObject *wrapObject(QObject *object) override
    {
        return object == wrapped ? &wrapper : object;
    }

    QObject *unwrapObject(QObject *object) override
    {
        return object == &wrapper ? wrapped : object;
    }

    QObject *wrapped = nullptr;
    QObject wrapper;
};

// Refuses the deletion of any object
class RefusingAdapter : public QWebChannelObjectAdapter
{
public:
    bool canDeleteObject(const QObject *) override { return false; }
};

// Answers the JSON form of any value
class CachingAdapter : public QWebChannelObjectAdapter
{
public:
    std::optional<QJsonValue> toJsonValue(const QVariant &) override
    {
        return QJsonValue(u"cached"_s);
    }
};

// Lets the channel observe a property of its own in place of the level of
// a Target
class ObservingAdapter : public QWebChannelObjectAdapter
{
public:
    QVariant readProperty(const QObject *object, const QMetaProperty &property) override
    {
        if (property.propertyIndex() == s_levelProperty)
            return level.value();
        return QWebChannelObjectAdapter::readProperty(object, property);
    }

    QUntypedBindable bindable(QObject *object, const QMetaProperty &property) override
    {
        if (property.propertyIndex() == s_levelProperty)
            return QUntypedBindable(&level);
        return QWebChannelObjectAdapter::bindable(object, property);
    }

    QProperty<int> level;
};

// Publishes nothing in place of any object
class HidingAdapter : public QWebChannelObjectAdapter
{
public:
    QObject *wrapObject(QObject *) override { return nullptr; }
};

// A channel with an adapter that publishes a Target to one client
struct Published
{
    explicit Published(QWebChannelObjectAdapter *adapter)
    {
        channel.setObjectAdapter(adapter);
        channel.registerObject(u"target"_s, &target);
        channel.connectTo(&transport);
    }

    Target target;
    Transport transport;
    QWebChannel channel;
};

class TestObjectAdapter : public QObject
{
    Q_OBJECT

private slots:
    void setObjectAdapter_noObjects_channelUsesAdapter();
    void setObjectAdapter_objectRegistered_isRefused();
    void setObjectAdapter_adapterOfOtherChannel_isRefused();
    void adapterDestroyed_channelForgetsAdapter();
    void channelDestroyed_adapterForgetsChannel();
    void channelDestroyed_adapterDisconnectsItsSignals();

    void init_readsPropertiesThroughAdapter();
    void setProperty_writesThroughAdapter();
    void invokeMethod_invokesThroughAdapterWithConvertedArguments();
    void deleteLater_adapterRefuses_objectSurvives();
    void invokeMethod_extensionDeleteLater_adapterInvokesIt();
    void invokeMethodByName_extensionDeleteLater_adapterInvokesIt();
    void deleteLaterByName_registeredObject_objectSurvives();
    void destroyed_adapterHidesObjects_clientGetsObject();
    void toJsonValue_adapterAnswers_clientGetsAnswer();
    void signal_adapterAdjustsArguments_clientGetsAdjusted();
    void propertyUpdate_adapterAdjustsArguments_clientGetsAdjusted();
    void bindable_adapterGivesOwnBindable_clientGetsItsChanges();

    void wrapObject_adapterGivesWrapper_clientGetsWrapper();
    void wrapObject_adapterGivesNull_clientGetsNull();
    void unwrapObject_clientPassesWrapper_methodGetsObject();

    void metaObject_adapterExtends_initListsExtension();
    void connectSignal_extensionSignal_adapterConnects();
    void emitSignal_subscribed_clientGetsSignal();
    void emitSignal_notSubscribed_isDropped();
    void disconnectSignal_lastClientLeaves_adapterDisconnects();
    void connectSignal_adapterRefusesAfterDefault_clientGetsNoSignal();
    void connectToSignal_objectDroppedConnection_clientGetsSignal();
    void defaultConnectSignal_objectLacksSignal_isRefused();
    void defaultReadProperty_objectLacksProperty_isRefused();

private:
    static QJsonObject initialize(Transport &transport);
    static QJsonArray propertyInfo(const QJsonObject &objects, const QString &object,
                                   int propertyIndex);
    static QJsonValue invoke(Transport &transport, const QJsonValue &object,
                             const QJsonValue &method, const QJsonArray &args);
    static void connectToSignal(Transport &transport, const QString &object, int signalIndex);
    static void disconnectFromSignal(Transport &transport, const QString &object,
                                     int signalIndex);
};

QJsonObject TestObjectAdapter::initialize(Transport &transport)
{
    transport.receive({ { u"type"_s, TypeInit }, { u"id"_s, 1 } });
    return transport.sent.constLast().value(u"data"_s).toObject();
}

QJsonArray TestObjectAdapter::propertyInfo(const QJsonObject &objects, const QString &object,
                                           int propertyIndex)
{
    return objects.value(object).toObject().value(u"properties"_s).toArray()
            .at(propertyIndex).toArray();
}

QJsonValue TestObjectAdapter::invoke(Transport &transport, const QJsonValue &object,
                                     const QJsonValue &method, const QJsonArray &args)
{
    transport.receive({ { u"type"_s, TypeInvokeMethod },
                        { u"id"_s, 2 },
                        { u"object"_s, object },
                        { u"method"_s, method },
                        { u"args"_s, args } });
    return transport.sent.constLast().value(u"data"_s);
}

void TestObjectAdapter::connectToSignal(Transport &transport, const QString &object,
                                        int signalIndex)
{
    transport.receive({ { u"type"_s, TypeConnectToSignal },
                        { u"object"_s, object },
                        { u"signal"_s, signalIndex } });
}

void TestObjectAdapter::disconnectFromSignal(Transport &transport, const QString &object,
                                             int signalIndex)
{
    transport.receive({ { u"type"_s, TypeDisconnectFromSignal },
                        { u"object"_s, object },
                        { u"signal"_s, signalIndex } });
}

void TestObjectAdapter::setObjectAdapter_noObjects_channelUsesAdapter()
{
    // GIVEN: A channel that publishes no objects.
    QWebChannel channel;
    QWebChannelObjectAdapter adapter;

    // WHEN: An adapter is set.
    channel.setObjectAdapter(&adapter);

    // THEN: Channel and adapter know each other.
    QCOMPARE(channel.objectAdapter(), &adapter);
    QCOMPARE(adapter.channel(), &channel);
}

void TestObjectAdapter::setObjectAdapter_objectRegistered_isRefused()
{
    // GIVEN: A channel that publishes an object.
    QWebChannel channel;
    Target target;
    channel.registerObject(u"target"_s, &target);
    QWebChannelObjectAdapter adapter;

    // WHEN: An adapter is set.
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(u"the channel already publishes objects"_s));
    channel.setObjectAdapter(&adapter);

    // THEN: The channel keeps accessing the objects directly.
    QCOMPARE(channel.objectAdapter(), nullptr);
    QCOMPARE(adapter.channel(), nullptr);
}

void TestObjectAdapter::setObjectAdapter_adapterOfOtherChannel_isRefused()
{
    // GIVEN: An adapter that is set on a channel.
    QWebChannel first;
    QWebChannel second;
    QWebChannelObjectAdapter adapter;
    first.setObjectAdapter(&adapter);

    // WHEN: The adapter is set on a second channel.
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(u"the adapter is already set on"_s));
    second.setObjectAdapter(&adapter);

    // THEN: The adapter stays with the first channel.
    QCOMPARE(second.objectAdapter(), nullptr);
    QCOMPARE(adapter.channel(), &first);
}

void TestObjectAdapter::adapterDestroyed_channelForgetsAdapter()
{
    // GIVEN: A channel with an adapter.
    QWebChannel channel;
    auto adapter = std::make_unique<QWebChannelObjectAdapter>();
    channel.setObjectAdapter(adapter.get());

    // WHEN: The adapter is destroyed.
    adapter.reset();

    // THEN: The channel has no adapter.
    QCOMPARE(channel.objectAdapter(), nullptr);
}

void TestObjectAdapter::channelDestroyed_adapterForgetsChannel()
{
    // GIVEN: An adapter that is set on a channel.
    QWebChannelObjectAdapter adapter;
    auto channel = std::make_unique<QWebChannel>();
    channel->setObjectAdapter(&adapter);

    // WHEN: The channel is destroyed.
    channel.reset();

    // THEN: The adapter has no channel.
    QCOMPARE(adapter.channel(), nullptr);
}

void TestObjectAdapter::channelDestroyed_adapterDisconnectsItsSignals()
{
    // GIVEN: A client subscribed to a signal that the adapter adds.
    ExtendingAdapter adapter;
    Target target;
    Transport transport;
    auto channel = std::make_unique<QWebChannel>();
    channel->setObjectAdapter(&adapter);
    channel->registerObject(u"target"_s, &target);
    channel->connectTo(&transport);
    initialize(transport);
    connectToSignal(transport, u"target"_s, s_extendedSignal);

    // WHEN: The channel is destroyed.
    channel.reset();

    // THEN: The adapter is asked to disconnect from the signal.
    QVERIFY(adapter.disconnected.contains(s_extendedSignal));
}

void TestObjectAdapter::init_readsPropertiesThroughAdapter()
{
    // GIVEN: A channel whose adapter answers each property with 42.
    OverridingAdapter adapter;
    Published published(&adapter);

    // WHEN: A client initializes.
    const QJsonObject objects = initialize(published.transport);

    // THEN: The client gets the answer of the adapter for the property.
    const QJsonArray value = propertyInfo(objects, u"target"_s, s_valueProperty);
    QCOMPARE(value.at(1).toString(), u"value"_s);
    QCOMPARE(value.at(3).toInt(), 42);
}

void TestObjectAdapter::setProperty_writesThroughAdapter()
{
    // GIVEN: A client of a channel whose adapter takes property writes.
    OverridingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);

    // WHEN: The client sets a property.
    published.transport.receive({ { u"type"_s, TypeSetProperty },
                        { u"object"_s, u"target"_s },
                        { u"property"_s, s_valueProperty },
                        { u"value"_s, 7 } });

    // THEN: The adapter gets the converted value, and the object is untouched.
    QCOMPARE(adapter.written, QVariant(7));
    QCOMPARE(published.target.value(), 0);
}

void TestObjectAdapter::invokeMethod_invokesThroughAdapterWithConvertedArguments()
{
    // GIVEN: A client of a channel whose adapter answers method calls.
    OverridingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);

    // WHEN: The client calls a method.
    const QJsonValue result =
            invoke(published.transport, u"target"_s, s_addMethod, { 2, 3 });

    // THEN: The adapter gets the arguments in the types of the parameters,
    // and the client gets the answer of the adapter.
    QCOMPARE(adapter.invoked, "add(int,int)");
    QCOMPARE(adapter.invokedArguments, QVariantList({ 2, 3 }));
    QCOMPARE(adapter.invokedArguments.at(0).metaType(), QMetaType::fromType<int>());
    QCOMPARE(result.toString(), u"answered"_s);
}

void TestObjectAdapter::deleteLater_adapterRefuses_objectSurvives()
{
    // GIVEN: A client that holds an object that a method returned, on a
    // channel whose adapter refuses deletions.
    RefusingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);
    const QJsonValue created =
            invoke(published.transport, u"target"_s, s_createMethod, {});
    QPointer<QObject> guard = published.target.findChild<QObject *>();

    // WHEN: The client deletes the object.
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Refusing to delete"_s));
    invoke(published.transport, created[u"id"_s], s_deleteLaterMethod, {});
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    // THEN: The object is still alive.
    QVERIFY(guard);
}

void TestObjectAdapter::invokeMethod_extensionDeleteLater_adapterInvokesIt()
{
    // GIVEN: A client of a channel whose adapter adds a method named
    // deleteLater and refuses deletions.
    ExtendingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);

    // WHEN: The client invokes the added method.
    invoke(published.transport, u"target"_s, s_extensionDeleteLaterMethod, { 1 });

    // THEN: The adapter invokes it instead of the channel deleting the object.
    QCOMPARE(adapter.invoked, QList<QByteArray>({ "deleteLater(int)" }));
}

void TestObjectAdapter::invokeMethodByName_extensionDeleteLater_adapterInvokesIt()
{
    // GIVEN: A client of a channel whose adapter adds a method named
    // deleteLater and refuses deletions.
    ExtendingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);

    // WHEN: The client invokes the added method by name.
    invoke(published.transport, u"target"_s, u"deleteLater"_s, { 1 });

    // THEN: The adapter invokes it instead of refusing a deletion.
    QCOMPARE(adapter.invoked, QList<QByteArray>({ "deleteLater(int)" }));
}

void TestObjectAdapter::deleteLaterByName_registeredObject_objectSurvives()
{
    // GIVEN: A client of a channel that publishes an object it registered.
    QWebChannelObjectAdapter adapter;
    Published published(&adapter);
    QPointer<QObject> registered = new QObject(&published.target);
    published.channel.registerObject(u"registered"_s, registered);
    initialize(published.transport);

    // WHEN: The client deletes the object, calling deleteLater by name.
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Not deleting non-wrapped object"_s));
    invoke(published.transport, u"registered"_s, u"deleteLater"_s, {});
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    // THEN: The object is still alive, because the channel did not create it.
    QVERIFY(registered);
}

void TestObjectAdapter::destroyed_adapterHidesObjects_clientGetsObject()
{
    // GIVEN: A client of a channel that publishes an object, and whose
    // adapter hides all objects that it sends.
    HidingAdapter adapter;
    Published published(&adapter);
    auto doomed = std::make_unique<QObject>();
    published.channel.registerObject(u"doomed"_s, doomed.get());
    initialize(published.transport);

    // WHEN: The object is destroyed.
    doomed.reset();

    // THEN: The client gets the destroyed signal with the object itself.
    const QJsonObject message = published.transport.sent.constLast();
    QCOMPARE(message[u"type"_s].toInt(), int(TypeSignal));
    QCOMPARE(message[u"signal"_s].toInt(), s_destroyedSignal);
    QCOMPARE(message[u"args"_s][0][u"id"_s].toString(), u"doomed"_s);
}

void TestObjectAdapter::toJsonValue_adapterAnswers_clientGetsAnswer()
{
    // GIVEN: A client of a channel whose adapter answers the JSON form of
    // each value.
    CachingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);

    // WHEN: The client calls a method that returns a string.
    const QJsonValue result = invoke(published.transport, u"target"_s, s_textMethod, {});

    // THEN: The client gets the JSON form of the adapter.
    QCOMPARE(result.toString(), u"cached"_s);
}

void TestObjectAdapter::signal_adapterAdjustsArguments_clientGetsAdjusted()
{
    // GIVEN: A client subscribed to a signal, on a channel whose adapter
    // adjusts signal arguments.
    OverridingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);
    connectToSignal(published.transport, u"target"_s, s_pingedSignal);

    // WHEN: The object emits the signal.
    emit published.target.pinged(u"original"_s);

    // THEN: The client gets the adjusted arguments.
    const QJsonObject message = published.transport.sent.constLast();
    QCOMPARE(message[u"type"_s].toInt(), int(TypeSignal));
    QCOMPARE(message[u"args"_s].toArray(), QJsonArray({ u"adjusted"_s }));
}

void TestObjectAdapter::propertyUpdate_adapterAdjustsArguments_clientGetsAdjusted()
{
    // GIVEN: An idle client of a channel that sends property updates at
    // once, and whose adapter adjusts signal arguments.
    OverridingAdapter adapter;
    Published published(&adapter);
    published.channel.setPropertyUpdateInterval(-1);
    initialize(published.transport);
    published.transport.receive({ { u"type"_s, TypeIdle } });

    // WHEN: A property of the object changes.
    published.target.setValue(5);

    // THEN: The update carries the adjusted arguments of the notify signal.
    const QJsonObject message = published.transport.sent.constLast();
    QCOMPARE(message[u"type"_s].toInt(), int(TypePropertyUpdate));
    const QJsonObject update = message[u"data"_s].toArray().at(0).toObject();
    const int notifySignal = Target::staticMetaObject.property(s_valueProperty)
                                     .notifySignalIndex();
    QCOMPARE(update[u"signals"_s].toObject()[QString::number(notifySignal)].toArray(),
             QJsonArray({ u"adjusted"_s }));
}

void TestObjectAdapter::bindable_adapterGivesOwnBindable_clientGetsItsChanges()
{
    // GIVEN: An idle client of a channel that sends property updates at
    // once, and whose adapter gives its own bindable for a property without
    // notify signal.
    ObservingAdapter adapter;
    Published published(&adapter);
    published.channel.setPropertyUpdateInterval(-1);
    initialize(published.transport);
    published.transport.receive({ { u"type"_s, TypeIdle } });

    // WHEN: The bindable of the adapter changes.
    adapter.level = 5;

    // THEN: The client gets the new value of the property.
    const QJsonObject message = published.transport.sent.constLast();
    QCOMPARE(message[u"type"_s].toInt(), int(TypePropertyUpdate));
    const QJsonObject update = message[u"data"_s].toArray().at(0).toObject();
    QCOMPARE(update[u"properties"_s].toObject()[QString::number(s_levelProperty)].toInt(), 5);
}

void TestObjectAdapter::wrapObject_adapterGivesWrapper_clientGetsWrapper()
{
    // GIVEN: A client of a channel whose adapter wraps the child of the object.
    WrappingAdapter adapter;
    adapter.wrapper.setObjectName(u"wrapper"_s);
    Published published(&adapter);
    adapter.wrapped = &published.target.m_child;
    initialize(published.transport);

    // WHEN: The client calls a method that returns the child.
    const QJsonValue result = invoke(published.transport, u"target"_s, s_childMethod, {});

    // THEN: The client gets the wrapper.
    const QJsonArray objectName =
            result[u"data"_s][u"properties"_s].toArray().at(0).toArray();
    QCOMPARE(objectName.at(1).toString(), u"objectName"_s);
    QCOMPARE(objectName.at(3).toString(), u"wrapper"_s);
}

void TestObjectAdapter::wrapObject_adapterGivesNull_clientGetsNull()
{
    // GIVEN: A client of a channel whose adapter hides all objects.
    HidingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);

    // WHEN: The client calls a method that returns an object.
    const QJsonValue result = invoke(published.transport, u"target"_s, s_childMethod, {});

    // THEN: The client gets null.
    QVERIFY(result.isNull());
}

void TestObjectAdapter::unwrapObject_clientPassesWrapper_methodGetsObject()
{
    // GIVEN: A client that holds the wrapper of the child of the object.
    WrappingAdapter adapter;
    Published published(&adapter);
    adapter.wrapped = &published.target.m_child;
    initialize(published.transport);
    const QJsonValue wrapper = invoke(published.transport, u"target"_s, s_childMethod, {});

    // WHEN: The client passes the wrapper to a method.
    invoke(published.transport, u"target"_s, s_takeMethod,
           { QJsonObject{ { u"id"_s, wrapper[u"id"_s] } } });

    // THEN: The method gets the child itself.
    QCOMPARE(published.target.m_taken, &published.target.m_child);
}

void TestObjectAdapter::metaObject_adapterExtends_initListsExtension()
{
    // GIVEN: A channel whose adapter publishes a Target as an Extension.
    ExtendingAdapter adapter;
    Published published(&adapter);

    // WHEN: A client initializes.
    const QJsonObject objects = initialize(published.transport);

    // THEN: The client gets the added property with the value of the adapter.
    const QJsonArray extra = propertyInfo(objects, u"target"_s, s_extraProperty);
    QCOMPARE(extra.at(1).toString(), u"extra"_s);
    QCOMPARE(extra.at(3).toString(), u"extra value"_s);
}

void TestObjectAdapter::connectSignal_extensionSignal_adapterConnects()
{
    // GIVEN: A client of a channel whose adapter adds a signal.
    ExtendingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);

    // WHEN: The client subscribes to the added signal.
    connectToSignal(published.transport, u"target"_s, s_extendedSignal);

    // THEN: The adapter connects to it.
    QVERIFY(adapter.connected.contains(s_extendedSignal));
}

void TestObjectAdapter::emitSignal_subscribed_clientGetsSignal()
{
    // GIVEN: A client subscribed to a signal that the adapter adds.
    ExtendingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);
    connectToSignal(published.transport, u"target"_s, s_extendedSignal);

    // WHEN: The adapter reports an emission of it.
    adapter.emitExtended(&published.target, 42);

    // THEN: The client gets the signal.
    const QJsonObject message = published.transport.sent.constLast();
    QCOMPARE(message[u"type"_s].toInt(), int(TypeSignal));
    QCOMPARE(message[u"signal"_s].toInt(), s_extendedSignal);
    QCOMPARE(message[u"args"_s].toArray(), QJsonArray({ 42 }));
}

void TestObjectAdapter::emitSignal_notSubscribed_isDropped()
{
    // GIVEN: A client that did not subscribe to a signal that the adapter adds.
    ExtendingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);
    const qsizetype sentBefore = published.transport.sent.size();

    // WHEN: The adapter reports an emission of it.
    adapter.emitExtended(&published.target, 42);

    // THEN: The client gets nothing.
    QCOMPARE(published.transport.sent.size(), sentBefore);
}

void TestObjectAdapter::disconnectSignal_lastClientLeaves_adapterDisconnects()
{
    // GIVEN: A client subscribed to a signal that the adapter adds.
    ExtendingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);
    connectToSignal(published.transport, u"target"_s, s_extendedSignal);

    // WHEN: The client unsubscribes.
    disconnectFromSignal(published.transport, u"target"_s, s_extendedSignal);

    // THEN: The adapter disconnects from the signal.
    QCOMPARE(adapter.disconnected, QList<int>({ s_extendedSignal }));
}

void TestObjectAdapter::connectSignal_adapterRefusesAfterDefault_clientGetsNoSignal()
{
    // GIVEN: A client that subscribed to a signal, which the adapter
    // refused after the default implementation connected to it.
    RegrettingAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Unable to connect"_s));
    connectToSignal(published.transport, u"target"_s, s_pingedSignal);
    const qsizetype sentBefore = published.transport.sent.size();

    // WHEN: The object emits the signal.
    emit published.target.pinged(u"ping"_s);

    // THEN: The client gets nothing.
    QCOMPARE(published.transport.sent.size(), sentBefore);
}

void TestObjectAdapter::connectToSignal_objectDroppedConnection_clientGetsSignal()
{
    // GIVEN: A client subscribed to a signal, whose object then dropped all
    // connections to it.
    QWebChannelObjectAdapter adapter;
    Published published(&adapter);
    initialize(published.transport);
    connectToSignal(published.transport, u"target"_s, s_pingedSignal);
    QObject::disconnect(&published.target, &Target::pinged, nullptr, nullptr);

    // WHEN: The client subscribes to the signal again, and the object emits it.
    connectToSignal(published.transport, u"target"_s, s_pingedSignal);
    emit published.target.pinged(u"ping"_s);

    // THEN: The client gets the signal.
    const QJsonObject message = published.transport.sent.constLast();
    QCOMPARE(message[u"type"_s].toInt(), int(TypeSignal));
    QCOMPARE(message[u"signal"_s].toInt(), s_pingedSignal);
}

void TestObjectAdapter::defaultConnectSignal_objectLacksSignal_isRefused()
{
    // GIVEN: A client of a channel whose adapter adds a signal, but leaves
    // it to the default implementation.
    BareExtendingAdapter adapter;
    Published published(&adapter);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Cannot read property"_s));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"no such signal"_s));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Unable to connect"_s));
    initialize(published.transport);

    // WHEN: The client subscribes to the added signal.
    // THEN: The default implementation refuses it, because the object has
    // no such signal.
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"no such signal at index"_s));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Unable to connect"_s));
    connectToSignal(published.transport, u"target"_s, s_extendedSignal);
}

void TestObjectAdapter::defaultReadProperty_objectLacksProperty_isRefused()
{
    // GIVEN: A channel whose adapter adds a property, but leaves it to the
    // default implementation.
    BareExtendingAdapter adapter;
    Published published(&adapter);

    // WHEN: A client initializes.
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Cannot read property extra"_s));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"no such signal"_s));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(u"Unable to connect"_s));
    const QJsonObject objects = initialize(published.transport);

    // THEN: The client gets no value for the added property.
    const QJsonArray extra = propertyInfo(objects, u"target"_s, s_extraProperty);
    QVERIFY(extra.at(3).isNull());
}

QTEST_MAIN(TestObjectAdapter)

#include "tst_qwebchannelobjectadapter.moc"
