#include "devices.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

#include <Solid/Block>
#include <Solid/PortableMediaPlayer>
#include <Solid/Device>
#include <Solid/DeviceInterface>
#include <Solid/StorageAccess>
#include <Solid/StorageDrive>
#include <Solid/StorageVolume>

namespace {

QString unescapeMountField(const QString &in)
{
    QString out;
    out.reserve(in.size());
    for (int i = 0; i < in.size(); ++i) {
        if (in[i] == QLatin1Char('\\') && i + 3 < in.size()) {
            bool ok = false;
            const int code = QStringView(in).mid(i + 1, 3).toInt(&ok, 8);
            if (ok) {
                out.append(QChar(code));
                i += 3;
                continue;
            }
        }
        out.append(in[i]);
    }
    return out;
}

struct MountTable {
    QHash<QString, QStringList> bySource;
    QHash<QString, QStringList> byMajMin;

    QStringList lookup(const QString &source, int major, int minor) const
    {
        const QString majMin = QStringLiteral("%1:%2").arg(major).arg(minor);
        QStringList out = byMajMin.value(majMin);
        if (out.isEmpty()) {
            const QString canonical = QFileInfo(source).canonicalFilePath();
            out = bySource.value(canonical);
            if (out.isEmpty())
                out = bySource.value(source);
        }
        // "/" primero, después por longitud (home antes que /var/...)
        std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
            if (a == QLatin1String("/") || b == QLatin1String("/"))
                return a == QLatin1String("/") && b != QLatin1String("/");
            if (a.size() != b.size())
                return a.size() < b.size();
            return a < b;
        });
        return out;
    }
};

MountTable readMountTable()
{
    MountTable table;
    QFile f(QStringLiteral("/proc/self/mountinfo"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return table;
    // /proc/self/mountinfo tiene size 0: no usar atEnd(), leer hasta que readLine() devuelva vacío.
    while (true) {
        const QByteArray raw = f.readLine();
        if (raw.isEmpty())
            break;
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty())
            continue;
        const QStringList fields = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const int sep = fields.indexOf(QStringLiteral("-"));
        if (sep < 0 || sep + 2 >= fields.size() || fields.size() < 5)
            continue;
        const QString majMin = fields.at(2);
        const QString mountPoint = unescapeMountField(fields.at(4));
        const QString source = unescapeMountField(fields.at(sep + 2));
        auto add = [&](QHash<QString, QStringList> &map, const QString &key) {
            if (key.isEmpty() || key == QLatin1String("none"))
                return;
            QStringList &list = map[key];
            if (!list.contains(mountPoint))
                list.append(mountPoint);
        };
        add(table.byMajMin, majMin);
        add(table.bySource, source);
        const QString canonical = QFileInfo(source).canonicalFilePath();
        if (!canonical.isEmpty() && canonical != source)
            add(table.bySource, canonical);
    }
    return table;
}

bool naturalLess(const QString &a, const QString &b)
{
    int i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const bool da = a[i].isDigit();
        const bool db = b[j].isDigit();
        if (da && db) {
            int i2 = i, j2 = j;
            while (i2 < a.size() && a[i2].isDigit())
                ++i2;
            while (j2 < b.size() && b[j2].isDigit())
                ++j2;
            const qlonglong na = a.mid(i, i2 - i).toLongLong();
            const qlonglong nb = b.mid(j, j2 - j).toLongLong();
            if (na != nb)
                return na < nb;
            i = i2;
            j = j2;
        } else {
            if (a[i].toLower() != b[j].toLower())
                return a[i].toLower() < b[j].toLower();
            ++i;
            ++j;
        }
    }
    return a.size() < b.size();
}

QString busLabel(Solid::StorageDrive::Bus bus)
{
    switch (bus) {
    case Solid::StorageDrive::Ide:
        return QStringLiteral("IDE");
    case Solid::StorageDrive::Usb:
        return QStringLiteral("USB");
    case Solid::StorageDrive::Ieee1394:
        return QStringLiteral("FireWire");
    case Solid::StorageDrive::Scsi:
        return QStringLiteral("SCSI");
    case Solid::StorageDrive::Sata:
        return QStringLiteral("SATA");
    case Solid::StorageDrive::Platform:
        return QStringLiteral("Platform");
    }
    return QStringLiteral("Disco");
}

QString parentDiskDevice(const QString &volumePath)
{
    static const QRegularExpression nvmeRe(QStringLiteral("^(/dev/nvme\\d+n\\d+)p\\d+$"));
    static const QRegularExpression mmcRe(QStringLiteral("^(/dev/mmcblk\\d+)p\\d+$"));
    static const QRegularExpression sdRe(QStringLiteral("^(/dev/[a-zA-Z]+)\\d+$"));
    auto m = nvmeRe.match(volumePath);
    if (m.hasMatch())
        return m.captured(1);
    m = mmcRe.match(volumePath);
    if (m.hasMatch())
        return m.captured(1);
    m = sdRe.match(volumePath);
    if (m.hasMatch())
        return m.captured(1);
    return QString();
}

int busRank(const QString &bus)
{
    if (bus == QLatin1String("NVMe"))
        return 0;
    if (bus == QLatin1String("SATA"))
        return 1;
    return 2;
}

bool diskLess(const DiskInfo &a, const DiskInfo &b)
{
    const int ra = busRank(a.bus), rb = busRank(b.bus);
    if (ra != rb)
        return ra < rb;
    return naturalLess(a.dev, b.dev);
}

} // namespace

bool isRootPartition(const PartitionInfo &p)
{
    return p.mounts.contains(QStringLiteral("/"));
}

bool isBootPartition(const PartitionInfo &p)
{
    return p.mounts.contains(QStringLiteral("/boot"));
}

QString partitionDisplayLabel(const PartitionInfo &p)
{
    if (isRootPartition(p))
        return QStringLiteral("Sistema");
    if (isBootPartition(p))
        return QStringLiteral("Boot");
    return p.label;
}

QString partitionKey(const PartitionInfo &p)
{
    return p.udi.isEmpty() ? p.dev : p.udi;
}

DeviceSnapshot queryDevices()
{
    DeviceSnapshot snap;
    const MountTable mounts = readMountTable();

    const QList<Solid::Device> driveDevices = Solid::Device::listFromType(Solid::DeviceInterface::StorageDrive);
    for (const Solid::Device &driveDev : driveDevices) {
        auto *sd = driveDev.as<Solid::StorageDrive>();
        if (!sd)
            continue;
        if (sd->driveType() == Solid::StorageDrive::CdromDrive)
            continue;

        DiskInfo disk;
        disk.udi = driveDev.udi();
        disk.model = driveDev.product().trimmed();
        if (disk.model.isEmpty())
            disk.model = driveDev.vendor().trimmed();
        disk.sizeBytes = sd->size();
        disk.bus = busLabel(sd->bus());
        disk.removable = sd->isRemovable();
        disk.hotplug = sd->isHotpluggable();
        disk.external = sd->bus() == Solid::StorageDrive::Usb
            || sd->bus() == Solid::StorageDrive::Ieee1394
            || disk.removable || disk.hotplug;

        qulonglong partBytesSum = 0;
        QString wholeDiskDev;
        QString wholeFsLabel;
        qulonglong wholeFsSize = 0;

        const QList<Solid::Device> volumeDevices = Solid::Device::listFromType(Solid::DeviceInterface::StorageVolume, driveDev.udi());
        for (const Solid::Device &volDev : volumeDevices) {
            auto *vol = volDev.as<Solid::StorageVolume>();
            auto *blk = volDev.as<Solid::Block>();
            if (!vol || !blk)
                continue;
            const QString devPath = blk->device();
            if (!devPath.startsWith(QLatin1String("/dev/")))
                continue;
            const QString devName = QFileInfo(devPath).fileName();
            if (devName.startsWith(QLatin1String("zram")) || devName.startsWith(QLatin1String("loop")))
                continue;

            if (vol->usage() == Solid::StorageVolume::PartitionTable) {
                wholeDiskDev = devName;
                wholeFsLabel = vol->label();
                wholeFsSize = vol->size();
                continue;
            }
            if (vol->usage() == Solid::StorageVolume::Unused)
                continue;

            PartitionInfo part;
            part.dev = devName;
            part.path = devPath;
            part.label = vol->label().trimmed();
            part.fs = vol->fsType();
            part.uuid = vol->uuid();
            part.udi = volDev.udi();
            part.sizeBytes = vol->size();
            part.mounts = mounts.lookup(devPath, blk->deviceMajor(), blk->deviceMinor());
            if (part.mounts.isEmpty()) {
                if (auto *acc = volDev.as<Solid::StorageAccess>()) {
                    if (acc->isAccessible() && !acc->filePath().isEmpty())
                        part.mounts.append(acc->filePath());
                }
            }
            if (part.fs.compare(QLatin1String("swap"), Qt::CaseInsensitive) == 0 && part.label.isEmpty() && part.mounts.isEmpty())
                continue;

            partBytesSum += part.sizeBytes;
            disk.parts.append(part);
        }

        // Disco con sistema de archivos directo, sin tabla de particiones.
        if (disk.parts.isEmpty() && !wholeFsLabel.isEmpty() && wholeFsSize > 0) {
            PartitionInfo part;
            part.dev = wholeDiskDev.isEmpty() ? QFileInfo(disk.model).fileName() : wholeDiskDev;
            part.path = QStringLiteral("/dev/") + part.dev;
            part.label = wholeFsLabel;
            part.sizeBytes = wholeFsSize;
            disk.parts.append(part);
        }
        if (disk.parts.isEmpty())
            continue;

        // Nombre y tamaño del disco a partir de sus particiones si Solid no los dio.
        if (disk.dev.isEmpty()) {
            if (!wholeDiskDev.isEmpty()) {
                disk.dev = wholeDiskDev;
            } else {
                for (const auto &p : disk.parts) {
                    const QString parent = parentDiskDevice(p.path);
                    if (!parent.isEmpty()) {
                        disk.dev = QFileInfo(parent).fileName();
                        break;
                    }
                }
            }
        }
        if (disk.dev.isEmpty())
            disk.dev = disk.udi.section(QLatin1Char('/'), -1);
        if (disk.dev.startsWith(QLatin1String("nvme")) || disk.model.contains(QLatin1String("NVMe"), Qt::CaseInsensitive))
            disk.bus = QStringLiteral("NVMe");
        if (disk.sizeBytes == 0)
            disk.sizeBytes = partBytesSum > 0 ? partBytesSum : wholeFsSize;

        std::sort(disk.parts.begin(), disk.parts.end(), [](const PartitionInfo &a, const PartitionInfo &b) {
            auto rank = [](const PartitionInfo &p) {
                if (isRootPartition(p))
                    return 0;
                if (isBootPartition(p))
                    return 1;
                return 2;
            };
            const int ra = rank(a), rb = rank(b);
            if (ra != rb)
                return ra < rb;
            return naturalLess(a.dev, b.dev);
        });

        if (disk.external) {
            snap.externalUsb.append(disk);
        } else {
            snap.internal.append(disk);
            snap.internalTotalBytes += disk.sizeBytes;
        }
    }

    std::sort(snap.internal.begin(), snap.internal.end(), diskLess);
    std::sort(snap.externalUsb.begin(), snap.externalUsb.end(), diskLess);

    snap.externalMtp = queryMtpDevices();
    return snap;
}

QVector<MtpDevice> queryMtpDevices()
{
    QVector<MtpDevice> out;
    const QList<Solid::Device> mediaDevices = Solid::Device::listFromType(Solid::DeviceInterface::PortableMediaPlayer);
    for (const Solid::Device &dev : mediaDevices) {
        auto *pmp = dev.as<Solid::PortableMediaPlayer>();
        if (!pmp)
            continue;
        const QStringList protocols = pmp->supportedProtocols();
        bool isMtp = protocols.isEmpty();
        for (const QString &pr : protocols) {
            if (pr.compare(QStringLiteral("mtp"), Qt::CaseInsensitive) == 0) {
                isMtp = true;
                break;
            }
        }
        if (!isMtp)
            continue;
        MtpDevice m;
        m.udi = dev.udi();
        m.vendor = dev.vendor().trimmed();
        m.product = dev.product().trimmed();
        m.name = dev.description().trimmed();
        if (m.name.isEmpty())
            m.name = !m.product.isEmpty() ? m.product : (!m.vendor.isEmpty() ? m.vendor : QStringLiteral("Dispositivo MTP"));
        m.url = QStringLiteral("mtp:/") + m.name;
        bool dup = false;
        for (const auto &x : out) {
            if (x.udi == m.udi) {
                dup = true;
                break;
            }
        }
        if (!dup)
            out.append(m);
    }
    std::sort(out.begin(), out.end(), [](const MtpDevice &a, const MtpDevice &b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });
    return out;
}
