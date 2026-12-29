# SPDX-License-Identifier: GPL-3.0-or-later

QT += dbus gui gui-private network positioning qml quick sensors
CONFIG += c++11 link_pkgconfig
PKGCONFIG += wayland-client gstreamer-app-1.0 gstreamer-video-1.0
LIBS += -ldl
QMAKE_LFLAGS_RELEASE += -pie -s
TARGET = harbour-guest-panel
isEmpty(IFISH_VERSION): IFISH_VERSION = dev
DEFINES += IFISH_VERSION=\\\"$$IFISH_VERSION\\\"
TRANSLATIONS = $$files($$PWD/translations/ifish_*.ts)
SOURCES = avc-service.cpp radio-link.cpp iap-mux.cpp wlan-link.cpp main.cpp direct-display.cpp firmware-setup.cpp host-hardware.cpp camera-link.cpp location-link.cpp home-overlay.cpp ipa-installer.cpp panel-wayland-client.c
HEADERS = watch-panel.h radio-link.h iap-mux.h wlan-link.h direct-display.h firmware-setup.h host-hardware.h camera-link.h location-link.h home-overlay.h ipa-installer.h panel-wayland-client.h
RESOURCES = setup.qrc
HEADERS += phone-display.h guest-lock.h cellular-report.h
HEADERS += audio-link.h camera-controls.h location-report.h
HEADERS += wifi-report.h
HEADERS += airdrop-link.h share-batch.h
SOURCES += airdrop-link.cpp
HEADERS += clock-pair.h clock-link.h alarm-pair.h
HEADERS += package-records.h
HEADERS += watch-timer-wake.h
SOURCES += watch-timer-wake.cpp
SOURCES += clock-link.cpp
SOURCES += audio-link.cpp

target.path = /usr/bin
launcher.files = harbour-guest-panel.desktop
launcher.path = /usr/share/applications
icon.files = harbour-guest-panel.png
icon.path = /usr/share/icons/hicolor/128x128/apps
service.files = harbour-guest-panel.service harbour-guest-watch.service
service.path = /usr/lib/systemd/user
INSTALLS += target launcher icon service
