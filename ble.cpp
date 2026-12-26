#include "devices/mclh09.h"
#include "ble.h"
#include "logger.h"

BLE::BLE(QSettings *config, QObject *parent) : QObject(parent), m_timer(new QTimer(this)), m_adapter(new Adapter(config, this)), m_devices(new DeviceList(config, parent)), m_events(QMetaEnum::fromType <Event> ())
{
    m_timeout = static_cast <quint16> (config->value("ble/join", 10).toInt());
    m_rssi = static_cast <qint16> (config->value("ble/rssi", 0).toInt());

    connect(m_timer, &QTimer::timeout, this, &BLE::timeout);
    connect(m_adapter, &Adapter::dataReceived, this, &BLE::dataReceived);
    connect(m_adapter, &Adapter::pollFailed, this, [this](const QString &address)
    {
        const Device &device = m_devices->value(address);

        if (!device.isNull() && device->type() == "mclh09")
        {
            MCLH09 *sensor = static_cast <MCLH09*> (device.data());
            sensor->setLastPoll(QDateTime::currentSecsSinceEpoch() - sensor->pollInterval() + 30);
        }
    });

    m_timer->setSingleShot(true);
    m_devices->init();

    for (auto it = m_devices->begin(); it != m_devices->end(); it++)
    {
        const Device &device = it.value();

        connect(device.data(), &DeviceObject::deviceUpdated, this, &BLE::deviceUpdated);
        connect(device.data(), &DeviceObject::endpointUpdated, this, &BLE::endpointUpdated);

        if (device->type() == "mclh09")
            device->parseData(QString(), QByteArray());
    }
}

BLE::~BLE(void)
{
    delete m_devices;
}

void BLE::setPermitJoin(bool enabled)
{
    if (m_devices->permitJoin() == enabled)
        return;

    logInfo << "Permit join" << (enabled ? "enabled" : "disabled");

    if (enabled && m_timeout)
        m_timer->start(m_timeout * 60000);
    else
        m_timer->stop();

    m_devices->setPermitJoin(enabled);
    m_devices->storeDatabase();
}

void BLE::togglePermitJoin(void)
{
    setPermitJoin(m_devices->permitJoin() ? false : true);
}

void BLE::updateDevice(const QString &deviceName, const QString &name, const QString &note, bool active, bool discovery, bool cloud)
{
    const Device &device = m_devices->byName(deviceName), &other = m_devices->byName(name);

    if (device.isNull())
        return;

    if (device != other && !other.isNull())
    {
        logWarning << device << "rename failed, name already in use";
        emit deviceEvent(device.data(), Event::nameDuplicate);
        return;
    }

    if (device->name() != name)
    {
        emit deviceEvent(device.data(), Event::aboutToRename);
        device->setName(name.isEmpty() ? device->address() : name);
    }

    if (device->active() != active)
    {
        device->setAvailability(active ? Availability::Unknown : Availability::Offline);
        device->setActive(active);
    }

    device->setNote(note);
    device->setDiscovery(discovery);
    device->setCloud(cloud);

    emit deviceEvent(device.data(), Event::updated);
    m_devices->storeDatabase(true);
}

void BLE::setDeviceProperty(const QString &deviceName, const QString &name, const QVariant &value)
{
    const Device &device = m_devices->byName(deviceName);

    if (device.isNull() || !device->active() || device->type() != "mclh09")
        return;

    if (name == "poll")
    {
        logInfo << device << "manual poll requested";
        m_adapter->pollDevice(device->address());
        return;
    }

    static_cast <MCLH09*> (device.data())->setProperty(name, value);
    m_devices->storeProperties();
}

void BLE::removeDevice(const QString &deviceName, bool blacklist)
{
    const Device &device = m_devices->byName(deviceName);

    if (device.isNull())
        return;

    if (blacklist)
    {
        logInfo << device << "added to blacklist";
        m_devices->blacklist().insert(device->address(), QJsonObject {{"name", device->name()}, {"timestamp", QDateTime::currentSecsSinceEpoch()}});
    }

    logInfo << device << "removed";
    emit deviceEvent(device.data(), Event::removed);

    m_devices->remove(device->address());
    m_devices->storeDatabase(true);
}

void BLE::unblockDevice(const QString &address)
{
    if (!m_devices->blacklist().contains(address))
        return;

    logInfo << "Device" << address << "removed from blacklist";
    m_devices->blacklist().remove(address);
    m_devices->storeDatabase(true);
}

void BLE::getProperties(const QString &deviceName)
{
    const Device &device = m_devices->byName(deviceName);

    if (device.isNull() || !device->active())
        return;

    if (device->type() == "mclh09")
        m_adapter->pollDevice(device->address());

    emit endpointUpdated(device.data());
}

void BLE::timeout(void)
{
    logInfo << "Permit join disabled by timeout";
    m_devices->setPermitJoin(false);
    m_devices->storeDatabase();
}

void BLE::dataReceived(const QString &address, const QString &uuid, const QByteArray &data, qint16 rssi)
{
    auto it = m_devices->find(address);
    bool check = false;

    if (it == m_devices->end() && m_devices->permitJoin() && !m_devices->blacklist().contains(address) && (!m_rssi || (rssi && rssi >= m_rssi)))
    {

        QList <QString> list = {SERVICE_UUID_BTHOME, SERVICE_UUID_MISCALE_V1, SERVICE_UUID_MISCALE_V2, SERVICE_UUID_MCLH09};
        Device device;

        switch (list.indexOf(uuid))
        {
            case 0:
                device = m_devices->create(address, DeviceList::DeviceType::bthome, QString());
                break;
            case 1:
            case 2:
                device = m_devices->create(address, DeviceList::DeviceType::miscale, QString());
                break;
            case 3:
                device = m_devices->create(address, DeviceList::DeviceType::mclh09, QString());
                break;
            default: break;
        }

        if (!device.isNull())
        {
            it = m_devices->insert(address, device);

            connect(device.data(), &DeviceObject::deviceUpdated, this, &BLE::deviceUpdated);
            connect(device.data(), &DeviceObject::endpointUpdated, this, &BLE::endpointUpdated);

            logInfo << device << "joined";
            check = true;
        }
    }

    if (it == m_devices->end() || !it.value()->active())
        return;

    if (it.value()->type() != "mclh09" || uuid == CHAR_UUID_MCLH09_BATTERY || uuid == CHAR_UUID_MCLH09_DATA)
        it.value()->updateLastSeen();

    if (rssi)
        it.value()->setRssi(rssi);

    if (it.value()->type() == "mclh09" && uuid != CHAR_UUID_MCLH09_BATTERY && uuid != CHAR_UUID_MCLH09_DATA)
    {
        MCLH09 *sensor = static_cast <MCLH09*> (it.value().data());
        qint64 now = QDateTime::currentSecsSinceEpoch();

        if (check || now - sensor->lastPoll() >= sensor->pollInterval())
        {
            sensor->setLastPoll(now);
            m_adapter->pollDevice(address);
        }
    }

    if (it.value()->parseData(uuid, data))
        m_devices->storeProperties();

    if (!check)
        return;

    emit deviceEvent(it.value().data(), Event::added);
    m_devices->storeDatabase(true);
}