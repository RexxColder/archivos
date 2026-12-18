#pragma once
// Generador mínimo de una imagen ISO9660 (un archivo HOLA.TXT con "hola mundo\n")
// para que las pruebas de IsoManager sean autocontenidas y no dependan de ISOs
// externas ni de datos del usuario.
#include <QByteArray>
#include <QFile>
#include <QList>
#include <QString>
#include <cstring>

namespace miniiso {

inline QByteArray le16(quint16 v)
{
    QByteArray b;
    b.append(char(v & 0xff));
    b.append(char((v >> 8) & 0xff));
    return b;
}

inline QByteArray be16(quint16 v)
{
    QByteArray b;
    b.append(char((v >> 8) & 0xff));
    b.append(char(v & 0xff));
    return b;
}

inline QByteArray both16(quint16 v)
{
    return le16(v) + be16(v);
}

inline QByteArray le32(quint32 v)
{
    QByteArray b;
    for (int i = 0; i < 4; ++i)
        b.append(char((v >> (8 * i)) & 0xff));
    return b;
}

inline QByteArray be32(quint32 v)
{
    QByteArray b;
    for (int i = 3; i >= 0; --i)
        b.append(char((v >> (8 * i)) & 0xff));
    return b;
}

inline QByteArray both32(quint32 v)
{
    return le32(v) + be32(v);
}

inline void put(QByteArray &dst, int offset, const QByteArray &src)
{
    std::memcpy(dst.data() + offset, src.constData(), size_t(src.size()));
}

inline QByteArray dirRecord(const QByteArray &name, quint32 lba, quint32 size, bool isDir)
{
    int recLen = 33 + int(name.size());
    if (name.size() % 2 == 0)
        ++recLen;
    QByteArray r(recLen, '\0');
    r[0] = char(recLen);
    put(r, 2, both32(lba));
    put(r, 10, both32(size));
    const unsigned char date[7] = {static_cast<unsigned char>(2024 - 1900), 1, 2, 3, 4, 5, 0};
    std::memcpy(r.data() + 18, date, 7);
    r[25] = isDir ? char(0x02) : char(0x00);
    put(r, 28, both16(1));
    r[32] = char(name.size());
    std::memcpy(r.data() + 33, name.constData(), size_t(name.size()));
    return r;
}

inline bool writeMiniIso(const QString &path)
{
    const int sector = 2048;
    const int totalSectors = 24;
    QByteArray img(totalSectors * sector, '\0');

    QByteArray pvd(sector, '\0');
    pvd[0] = 1;
    std::memcpy(pvd.data() + 1, "CD001", 5);
    pvd[6] = 1;
    std::memcpy(pvd.data() + 8, "ARCHIVOS", 8);
    std::memcpy(pvd.data() + 40, "MINI_ISO", 8);
    put(pvd, 80, both32(totalSectors));
    put(pvd, 120, both16(1));
    put(pvd, 124, both16(1));
    put(pvd, 128, both16(sector));
    put(pvd, 132, both32(10));
    put(pvd, 140, le32(18));
    put(pvd, 144, le32(0));
    put(pvd, 148, be32(19));
    put(pvd, 152, be32(0));
    put(pvd, 156, dirRecord(QByteArray(1, '\0'), 20, sector, true));
    pvd[881] = 1;
    put(img, 16 * sector, pvd);

    QByteArray term(sector, '\0');
    term[0] = char(0xff);
    std::memcpy(term.data() + 1, "CD001", 5);
    term[6] = 1;
    put(img, 17 * sector, term);

    QByteArray lpt(sector, '\0');
    lpt[0] = 1;
    put(lpt, 2, le32(20));
    lpt[6] = 1;
    lpt[7] = 0;
    put(img, 18 * sector, lpt);

    QByteArray mpt(sector, '\0');
    mpt[0] = 1;
    put(mpt, 2, be32(20));
    mpt[6] = 0;
    mpt[7] = 1;
    put(img, 19 * sector, mpt);

    const QByteArray content("hola mundo\n");
    QByteArray root(sector, '\0');
    int off = 0;
    const QList<QByteArray> recs = {
        dirRecord(QByteArray(1, '\0'), 20, sector, true),
        dirRecord(QByteArray(1, '\1'), 20, sector, true),
        dirRecord(QByteArray("HOLA.TXT;1"), 21, quint32(content.size()), false),
    };
    for (const QByteArray &rec : recs) {
        put(root, off, rec);
        off += rec.size();
    }
    put(img, 20 * sector, root);
    put(img, 21 * sector, content);

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const qint64 n = f.write(img);
    f.close();
    return n == img.size();
}

} // namespace miniiso
