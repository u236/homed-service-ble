#include <QDBusInterface>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QTimer>
#include "adapter.h"
#include "device.h"
#include "logger.h"

Adapter::Adapter(QSettings *config, QObject *parent) : QObject(parent), m_bus(QDBusConnection::systemBus())
{
    qDBusRegisterMetaType <PropertyList> ();
    qDBusRegisterMetaType <InterfaceList> ();
    qDBusRegisterMetaType <ManagedObjectList> ();

    m_path = QString("/org/bluez/%1").arg(config->value("ble/adapter", "hci0").toString());
    m_debug = config->value("ble/debug", false).toBool();

    m_bus.connect("org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "InterfacesAdded", this, SLOT(interfacesAdded(QDBusMessage)));
    m_bus.connect("org.bluez", QString(), "org.freedesktop.DBus.Properties", "PropertiesChanged", this, SLOT(propertiesChanged(QDBusMessage)));

    startDiscovery();
}

QString Adapter::devicePath(const QString &address)
{
    return QString("%1/dev_%2").arg(m_path, QString(address).toUpper().replace(':', '_'));
}

void Adapter::pollDevice(const QString &address)
{
    QString devPath = devicePath(address);
    QDBusInterface manager("org.bluez", "/", "org.freedesktop.DBus.ObjectManager", m_bus);
    QDBusReply <ManagedObjectList> objectsReply = manager.call("GetManagedObjects");

    if (!objectsReply.isValid() || !objectsReply.value().contains(QDBusObjectPath(devPath)) || m_polling.contains(address))
        return;

    QDBusInterface device("org.bluez", devPath, "org.bluez.Device1", m_bus);

    if (!device.isValid())
        return;

    quint32 seq = ++m_pollSeq;
    m_polling.insert(address, seq);
    logDebug(m_debug) << "Connecting to" << address << "for GATT poll...";

    QTimer::singleShot(10000, this, [this, address, seq]()
    {
        if (m_polling.value(address) == seq)
        {
            logDebug(m_debug) << "GATT poll timeout for" << address;
            finishPoll(address);
            emit pollFailed(address);
        }
    });

    if (device.property("ServicesResolved").toBool())
    {
        readCharacteristics(address);
        return;
    }

    QDBusPendingCall call = device.asyncCall("Connect");
    QDBusPendingCallWatcher *watcher = new QDBusPendingCallWatcher(call, this);

    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, address, seq](QDBusPendingCallWatcher *w)
    {
        QDBusPendingReply <> reply = *w;
        w->deleteLater();

        if (m_polling.value(address) != seq)
            return;

        if (reply.isError())
        {
            logDebug(m_debug) << "GATT connect to" << address << "failed:" << reply.error().message();
            finishPoll(address);
            emit pollFailed(address);
            return;
        }

        logDebug(m_debug) << "Connected to" << address << ", waiting for ServicesResolved...";

        QDBusInterface dev("org.bluez", devicePath(address), "org.bluez.Device1", m_bus);
        if (dev.property("ServicesResolved").toBool())
            readCharacteristics(address);
    });
}

void Adapter::readCharacteristics(const QString &address)
{
    QString devPath = devicePath(address);
    QDBusInterface manager("org.bluez", "/", "org.freedesktop.DBus.ObjectManager", m_bus);
    QDBusReply <ManagedObjectList> reply = manager.call("GetManagedObjects");
    int found = 0;

    logDebug(m_debug) << "Reading GATT characteristics for" << address;

    if (reply.isValid())
    {
        const ManagedObjectList &objects = reply.value();

        for (auto it = objects.begin(); it != objects.end(); it++)
        {
            QString objPath = it.key().path();

            if (!objPath.startsWith(devPath + "/") || !it.value().contains("org.bluez.GattCharacteristic1"))
                continue;

            PropertyList charProps = it.value().value("org.bluez.GattCharacteristic1");
            QString uuid = charProps.value("UUID").toString().toLower();

            if (uuid != CHAR_UUID_MCLH09_BATTERY && uuid != CHAR_UUID_MCLH09_DATA)
                continue;

            found++;
            QDBusInterface characteristic("org.bluez", objPath, "org.bluez.GattCharacteristic1", m_bus);
            QDBusReply <QByteArray> valReply = characteristic.call("ReadValue", PropertyList());

            if (valReply.isValid())
            {
                logDebug(m_debug) << "Device" << address << "GATT char" << uuid << "read:" << valReply.value().toHex(':');
                emit dataReceived(address, uuid, valReply.value(), 0);
            }
            else
            {
                logDebug(m_debug) << "Device" << address << "GATT char" << uuid << "read error:" << valReply.error().message();
            }
        }
    }

    if (!found)
        logDebug(m_debug) << "No matching GATT characteristics found for" << address;

    finishPoll(address);
}

void Adapter::finishPoll(const QString &address)
{
    if (!m_polling.remove(address))
        return;

    QDBusInterface device("org.bluez", devicePath(address), "org.bluez.Device1", m_bus);
    if (device.isValid())
        device.asyncCall("Disconnect");
}

void Adapter::startDiscovery(void)
{
    QDBusInterface interface("org.bluez", m_path, "org.bluez.Adapter1", m_bus);
    QDBusMessage reply;

    interface.call("SetDiscoveryFilter", PropertyList {{"Transport", QString("le")}, {"DuplicateData", true}});
    reply = interface.call("StartDiscovery");

    if (reply.type() == QDBusMessage::ErrorMessage)
    {
        if (reply.errorName() != "org.bluez.Error.InProgress")
            logWarning << "Adapter" << m_path << "discovery start failed:" << reply.errorMessage();

        return;
    }

    logInfo << "Adapter" << m_path << "discovery started";
}

void Adapter::parseProperties(const QString &path, const PropertyList &properties)
{
    PropertyList serviceData = qdbus_cast <PropertyList> (properties.value("ServiceData"));
    QString name = properties.value("Name").toString();
    QString address;
    qint16 rssi;

    if (!path.startsWith(QString("%1/").arg(m_path)))
        return;

    if (name.isEmpty())
    {
        QDBusInterface device("org.bluez", path, "org.bluez.Device1", m_bus);
        if (device.isValid())
            name = device.property("Name").toString();
    }

    address = path.mid(path.lastIndexOf('/') + 5).replace('_', ':').toLower();
    rssi = static_cast <qint16> (properties.value("RSSI").toInt());

    if (name == "MCLH-09")
    {
        emit dataReceived(address, SERVICE_UUID_MCLH09, QByteArray(), rssi);
        return;
    }

    if (serviceData.isEmpty())
    {
        if (rssi)
            emit dataReceived(address, QString(), QByteArray(), rssi);

        return;
    }

    for (auto it = serviceData.begin(); it != serviceData.end(); it++)
    {
        QByteArray data = it.value().toByteArray();
        logDebug(m_debug) << "Device" << address << "service data" << it.key() << "received:" << data.toHex(':');
        emit dataReceived(address, it.key(), data, rssi);
    }
}

void Adapter::interfacesAdded(const QDBusMessage &message)
{
    QString path = message.arguments().value(0).value <QDBusObjectPath> ().path();
    InterfaceList interfaces = qdbus_cast <InterfaceList> (message.arguments().value(1));

    if (path == m_path && interfaces.contains("org.bluez.Adapter1"))
    {
        startDiscovery();
        return;
    }

    parseProperties(path, interfaces.value("org.bluez.Device1"));
}

void Adapter::propertiesChanged(const QDBusMessage &message)
{
    QString name = message.arguments().value(0).toString();
    PropertyList properties = qdbus_cast <PropertyList> (message.arguments().value(1));

    if (name == "org.bluez.Adapter1" && message.path() == m_path && properties.value("Powered").toBool())
    {
        startDiscovery();
        return;
    }

    if (name != "org.bluez.Device1")
        return;

    if (properties.value("ServicesResolved").toBool())
    {
        QString address = message.path().mid(message.path().lastIndexOf('/') + 5).replace('_', ':').toLower();
        if (m_polling.contains(address))
        {
            readCharacteristics(address);
            return;
        }
    }

    parseProperties(message.path(), properties);
}