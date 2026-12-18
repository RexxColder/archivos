#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

struct PartitionInfo {
    QString dev;       // sda1
    QString path;      // /dev/sda1
    QString label;
    QString fs;
    QString uuid;
    QString udi;
    qulonglong sizeBytes = 0;
    QStringList mounts;

    bool mounted() const { return !mounts.isEmpty(); }
};

struct DiskInfo {
    QString udi;
    QString dev;       // sda, nvme0n1
    QString model;
    QString bus;       // NVMe, SATA, USB...
    qulonglong sizeBytes = 0;
    bool removable = false;
    bool hotplug = false;
    bool external = false;
    QVector<PartitionInfo> parts;
};

struct MtpDevice {
    QString udi;
    QString name;
    QString vendor;
    QString product;
    QString url; // mtp:/<name>
};

struct DeviceSnapshot {
    QVector<DiskInfo> internal;
    QVector<DiskInfo> externalUsb;
    QVector<MtpDevice> externalMtp;
    qulonglong internalTotalBytes = 0;

    int externalCount() const { return int(externalUsb.size() + externalMtp.size()); }
};

DeviceSnapshot queryDevices();
QVector<MtpDevice> queryMtpDevices();

bool isRootPartition(const PartitionInfo &p);
bool isBootPartition(const PartitionInfo &p);
QString partitionDisplayLabel(const PartitionInfo &p);
QString partitionKey(const PartitionInfo &p);
