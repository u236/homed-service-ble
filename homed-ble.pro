include(../homed-common/homed-common.pri)
include(../homed-common/homed-endpoint.pri)
include(../homed-common/homed-parser.pri)

HEADERS += \
    adapter.h \
    ble.h \
    controller.h \
    device.h \
    devices/bthome.h \
    devices/mclh09.h \
    devices/miscale.h

SOURCES += \
    adapter.cpp \
    ble.cpp \
    controller.cpp \
    device.cpp \
    devices/bthome.cpp \
    devices/mclh09.cpp \
    devices/miscale.cpp

QT += dbus
