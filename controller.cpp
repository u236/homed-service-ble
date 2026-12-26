#include "controller.h"
#include "logger.h"
#include "parser.h"

Controller::Controller(const QString &configFile) : HOMEd(SERVICE_VERSION, configFile, true), m_deviceDataTimer(new QTimer(this)), m_propertiesTimer(new QTimer(this)), m_ble(new BLE(getConfig(), this)), m_commands(QMetaEnum::fromType <Command> ())
{
    m_haPrefix = getConfig()->value("homeassistant/prefix", "homeassistant").toString();
    m_haStatus = getConfig()->value("homeassistant/status", "homeassistant/status").toString();
    m_haEnabled = getConfig()->value("homeassistant/enabled", false).toBool();
    m_haUpdate = getConfig()->value("homeassistant/update", false).toBool();

    connect(m_deviceDataTimer, &QTimer::timeout, this, &Controller::updateDeviceData);
    connect(m_propertiesTimer, &QTimer::timeout, this, &Controller::updateProperties);

    connect(m_ble, &BLE::deviceEvent, this, &Controller::deviceEvent);
    connect(m_ble, &BLE::deviceUpdated, this, &Controller::deviceUpdated);
    connect(m_ble, &BLE::endpointUpdated, this, &Controller::endpointUpdated);

    m_deviceDataTimer->start(UPDATE_DEVICE_DATA_INTERVAL);
    m_propertiesTimer->setSingleShot(true);
}

void Controller::publishExposes(DeviceObject *device, bool remove)
{
    device->publishExposes(this, device->address(), device->address().remove(':'), m_haPrefix, m_haEnabled, m_haUpdate, m_ble->devices()->names(), remove);

    if (remove)
        return;

    m_propertiesTimer->start(UPDATE_PROPERTIES_DELAY);
}

void Controller::publishProperties(DeviceObject *device)
{
    const Endpoint &endpoint = device->endpoints().value(DEFAULT_ENDPOINT);
    QList <QString> list = {"action", "event", "scene"};
    QMap <QString, QVariant> map = {{"rssi", device->rssi()}};

    if (endpoint->properties().isEmpty())
        return;

    for (auto it = endpoint->properties().begin(); it != endpoint->properties().end(); NULL)
    {
        map.insert(it.key(), Parser::fixPrecision(it.value()));

        if (list.contains(it.key().split('_').value(0)))
        {
            it = endpoint->properties().erase(it);
            continue;
        }

        it++;
    }

    mqttPublish(mqttTopic("fd/%1/%2").arg(serviceTopic(), m_ble->devices()->names() ? device->name() : device->address()), QJsonObject::fromVariantMap(map));
}

void Controller::quit(void)
{
    delete m_ble;
    HOMEd::quit();
}

void Controller::mqttConnected(void)
{
    mqttSubscribe(mqttTopic("command/%1").arg(serviceTopic()));

    for (auto it = m_ble->devices()->begin(); it != m_ble->devices()->end(); it++)
        publishExposes(it.value().data());

    if (m_haEnabled)
    {
        mqttPublishDiscovery("BLE", SERVICE_VERSION, m_haPrefix, true);
        mqttSubscribe(m_haStatus);
    }

    m_lastSeen.clear();
    updateDeviceData();

    m_ble->devices()->storeDatabase();
    mqttPublishService();
    mqttSubscribe(mqttTopic("td/%1/#").arg(serviceTopic()));
}

void Controller::mqttReceived(const QByteArray &message, const QMqttTopicName &topic)
{
    QString subTopic = topic.name().replace(0, mqttTopic().length(), QString());
    QJsonObject json = QJsonDocument::fromJson(message).object();

    if (subTopic == QString("command/%1").arg(serviceTopic()))
    {
        switch (static_cast <Command> (m_commands.keyToValue(json.value("action").toString().toUtf8().constData())))
        {
            case Command::restartService:
                logWarning << "Restart request received...";
                mqttPublish(topic.name(), QJsonObject(), true);
                QCoreApplication::exit(EXIT_RESTART);
                break;

            case Command::setPermitJoin:
                m_ble->setPermitJoin(json.value("enabled").toBool());
                break;

            case Command::togglePermitJoin:
                m_ble->togglePermitJoin();
                break;

            case Command::updateDevice:
                m_ble->updateDevice(json.value("device").toString(), mqttSafe(json.value("name").toString()), json.value("note").toString(), json.value("active").toBool(true), json.value("discovery").toBool(), json.value("cloud").toBool());
                break;

            case Command::removeDevice:
                m_ble->removeDevice(json.value("device").toString(), json.value("blacklist").toBool());
                break;

            case Command::unblockDevice:
                m_ble->unblockDevice(json.value("device").toString());
                break;

            case Command::getProperties:
                m_ble->getProperties(json.value("device").toString());
                break;
        }
    }
    else if (topic.name() == m_haStatus)
    {
        if (message != "online")
            return;

        m_propertiesTimer->start(UPDATE_PROPERTIES_DELAY);
    }
    else if (subTopic.startsWith(QString("td/%1/").arg(serviceTopic())))
    {
        QString deviceName = subTopic.mid(QString("td/%1/").arg(serviceTopic()).length());

        for (auto it = json.begin(); it != json.end(); it++)
            m_ble->setDeviceProperty(deviceName, it.key(), it.value().toVariant());
    }
}

void Controller::updateDeviceData(void)
{
    qint64 now = QDateTime::currentSecsSinceEpoch();

    for (auto it = m_ble->devices()->begin(); it != m_ble->devices()->end(); it++)
    {
        const Device &device = it.value();
        Availability check = device->availability();

        device->setAvailability(device->active() && (device->passive() || now - device->lastSeen() <= AVAILABILITY_TIMEOUT) ? Availability::Online : Availability::Offline);

        if (device->availability() == check && m_lastSeen.value(device->address()) == device->lastSeen())
            continue;

        mqttPublish(mqttTopic("device/%1/%2").arg(serviceTopic(), m_ble->devices()->names() ? device->name() : device->address()), {{"lastSeen", device->lastSeen()}, {"status", device->availability() == Availability::Online ? "online" : "offline"}}, true);
        m_lastSeen.insert(device->address(), device->lastSeen());
    }
}

void Controller::updateProperties(void)
{
    for (auto it = m_ble->devices()->begin(); it != m_ble->devices()->end(); it++)
    {
        const Device &device = it.value();

        if (!device->active())
            continue;

        publishProperties(device.data());
    }
}

void Controller::deviceEvent(DeviceObject *device, BLE::Event event)
{
    bool check = true, remove = false;

    switch (event)
    {
        case BLE::Event::aboutToRename:
        case BLE::Event::removed:
            mqttPublish(mqttTopic("device/%1/%2").arg(serviceTopic(), m_ble->devices()->names() ? device->name() : device->address()), QJsonObject(), true);
            remove = true;
            break;

        case BLE::Event::updated:
            mqttPublish(mqttTopic("device/%1/%2").arg(serviceTopic(), m_ble->devices()->names() ? device->name() : device->address()), {{"lastSeen", device->lastSeen()}, {"status", device->availability() == Availability::Online ? "online" : "offline"}}, true);
            break;

        default:
            check = false;
            break;
    }

    if (check)
        publishExposes(device, remove);

    mqttPublish(mqttTopic("event/%1").arg(serviceTopic()), {{"device", device->name()}, {"event", m_ble->eventName(event)}});
}

void Controller::deviceUpdated(DeviceObject *device)
{
    publishExposes(device);
    m_ble->devices()->storeDatabase(true);
}

void Controller::endpointUpdated(DeviceObject *device)
{
    publishProperties(device);
}
