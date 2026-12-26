#ifndef BLE_H
#define BLE_H

#include <QMetaEnum>
#include "adapter.h"
#include "device.h"

class BLE : public QObject
{
    Q_OBJECT

public:

    BLE(QSettings *config, QObject *parent);
    ~BLE(void);

    enum class Event
    {
        nameDuplicate,
        aboutToRename,
        added,
        updated,
        removed
    };

    Q_ENUM(Event)

    inline DeviceList *devices(void) { return m_devices; }
    inline const char *eventName(Event event) { return m_events.valueToKey(static_cast <int> (event)); }

    void setPermitJoin(bool enabled);
    void togglePermitJoin(void);

    void updateDevice(const QString &deviceName, const QString &name, const QString &note, bool active, bool discovery, bool cloud);
    void removeDevice(const QString &deviceName, bool blacklist);
    void unblockDevice(const QString &address);

    void getProperties(const QString &deviceName);
    void setDeviceProperty(const QString &deviceName, const QString &name, const QVariant &value);


private:

    QTimer *m_timer;
    Adapter *m_adapter;
    DeviceList *m_devices;

    QMetaEnum m_events;
    quint16 m_timeout;
    qint16 m_rssi;

private slots:

    void timeout(void);
    void dataReceived(const QString &address, const QString &uuid, const QByteArray &data, qint16 rssi);

signals:

    void deviceEvent(DeviceObject *device, BLE::Event event);
    void deviceUpdated(DeviceObject *device);
    void endpointUpdated(DeviceObject *device);

};

#endif
