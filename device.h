#ifndef DEVICE_H
#define DEVICE_H

#define DEFAULT_ENDPOINT            0
#define STORE_DATABASE_DELAY        20
#define STORE_PROPERTIES_DELAY      1000
#define STORE_PROPERTIES_INTERVAL   60000

#define SERVICE_UUID_BTHOME         "0000fcd2-0000-1000-8000-00805f9b34fb"
#define SERVICE_UUID_MISCALE_V1     "0000181d-0000-1000-8000-00805f9b34fb"
#define SERVICE_UUID_MISCALE_V2     "0000181b-0000-1000-8000-00805f9b34fb"
#define SERVICE_UUID_MCLH09         "c44cb600-eac7-11e3-acb8-0002a5d5c51b"

#define CHAR_UUID_MCLH09_BATTERY    "00002a19-0000-1000-8000-00805f9b34fb"
#define CHAR_UUID_MCLH09_DATA       "55482920-eacb-11e3-918a-0002a5d5c51b"

#include <QMetaEnum>
#include "endpoint.h"

class EndpointObject : public AbstractEndpointObject
{

public:

    EndpointObject(quint8 id, const Device &device) :
        AbstractEndpointObject(id, device) {}

    inline QMap <QString, QVariant> &properties(void) { return m_properties; }

private:

    QMap <QString, QVariant> m_properties;

};

class DeviceObject : public AbstractDeviceObject
{
    Q_OBJECT

public:

    DeviceObject(const QString &address, const QString &name, QMap <QString, QVariant> &exposeOptions) :
        AbstractDeviceObject(name.isEmpty() ? address : name), m_address(address), m_lastSeen(0), m_rssi(0), m_passive(false), m_exposeOptions(exposeOptions) {}

    virtual bool parseData(const QString &uuid, const QByteArray &data) = 0;

    inline QString type(void) { return m_type; }
    inline QString address(void) { return m_address; }

    inline qint64 lastSeen(void) { return m_lastSeen; }
    inline void setLastSeen(qint64 value) { m_lastSeen = value; }
    inline void updateLastSeen(void) { m_lastSeen = QDateTime::currentSecsSinceEpoch(); }

    inline qint16 rssi(void) { return m_rssi; }
    inline void setRssi(qint16 value) { m_rssi = value; }

    inline bool passive(void) { return m_passive; }
    inline void setPassive(bool value) { m_passive = value; }

    bool addExpose(const QString &exposeName);

protected:

    QString m_type, m_address;
    qint64 m_lastSeen;
    qint16 m_rssi;
    bool m_passive;

    QMap <QString, QVariant> &m_exposeOptions;

signals:

    void deviceUpdated(DeviceObject *device);
    void endpointUpdated(DeviceObject *device);

};

class DeviceList : public QObject, public QMap <QString, Device>
{
    Q_OBJECT

public:

    enum class DeviceType
    {
        bthome,
        miscale,
        mclh09
    };

    DeviceList(QSettings *config, QObject *parent);
    ~DeviceList(void);

    inline bool names(void) { return m_names; }

    inline bool permitJoin(void) { return m_permitJoin; }
    inline void setPermitJoin(bool value) { m_permitJoin = value; }

    inline QJsonObject &blacklist(void) { return m_blacklist; }

    void init(void);
    void storeDatabase(bool sync = false);
    void storeProperties(void);

    Device create(const QString &address, DeviceType type, const QString &name);
    Device byName(const QString &name);

    Q_ENUM(DeviceType)

private:

    QTimer *m_databaseTimer, *m_propertiesTimer;

    QMetaEnum m_deviceTypes;
    QFile m_databaseFile, m_propertiesFile;
    qint64 m_propertiesTime;
    bool m_names, m_sync, m_permitJoin;

    QJsonObject m_blacklist;
    QMap <QString, QVariant> m_exposeOptions;

    void unserializeDevices(const QJsonArray &devices);
    void unserializeProperties(const QJsonObject &properties);

    QJsonArray serializeDevices(void);
    QJsonObject serializeProperties(void);

private slots:

    void writeDatabase(void);
    void writeProperties(void);

};

inline QDebug operator << (QDebug debug, DeviceObject *device) { return debug << "device" << device->name(); }
inline QDebug operator << (QDebug debug, const Device &device) { return debug << "device" << device->name(); }

#endif
