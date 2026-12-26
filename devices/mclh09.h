#ifndef DEVICES_MCLH09_H
#define DEVICES_MCLH09_H

#include "device.h"

class MCLH09 : public DeviceObject
{

public:

    MCLH09(const QString &address, const QString &name, QMap <QString, QVariant> &exposeOptions) :
        DeviceObject(address, name, exposeOptions), m_lastPoll(0), m_initialized(false) { m_type = "mclh09"; }

    bool parseData(const QString &uuid, const QByteArray &data) override;
    void setProperty(const QString &name, const QVariant &value);

    inline qint64 lastPoll(void) { return m_lastPoll; }
    inline void setLastPoll(qint64 value) { m_lastPoll = value; }
    qint64 pollInterval(void);

private:

    qint64 m_lastPoll;
    bool m_initialized;

    void initExposes(void);
    double interpolate(double value, const QList <double> &input, const QList <double> &output, bool limit = false);

};

#endif